// The app's window against the Studio page, offscreen (Phase 3).
//
// Step 2: the menubar the window builds is engine/actions' menus exactly
// (titles, entries, separators, submenus), and for the page's menus the
// Studio's labels, key hints and check states (tests/golden/actions). Every
// key the page maps reaches its action and no two actions share a key.
// Running the actions changes what the page's handlers change. Step 1: the
// look resolves (fonts, weights, the sheet) from the static library.

#include <gtest/gtest-spi.h>
#include <gtest/gtest.h>

#include <condition_variable>
#include <mutex>
#include <thread>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDir>
#include <QMenu>
#include <QMenuBar>
#include <QDialog>
#include <QMessageBox>
#include <QEventLoop>
#include <QTimer>
#include <QAbstractButton>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QGroupBox>
#include <QLayout>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QImage>
#include <QColorSpace>
#include <QMouseEvent>
#include <QComboBox>
#include <QFile>
#include <QProgressBar>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QStandardPaths>
#include <QProcess>
#include <QSettings>
#include <QClipboard>
#include <QNetworkAccessManager>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QPointer>
#include <QUrl>
#include <QTest>
#include <QToolButton>
#include <QThreadPool>
#include <QTreeWidget>

#include "clean_compression.hpp"
#include <QCryptographicHash>
#include "pixel_profile.hpp"
#include "disk_cache.hpp"
#include "paths.hpp"
#include "json_lines.hpp"
#include "rudra/core/hdr10.hpp"
#include "rudra/video/ffmpeg_check.hpp"   // A2 test: is prores_ks there
#include "rudra/deliver/sequence_encode.hpp"   // A2 test: the movie's colour tags
#include "rudra/platform/hash.hpp"
#include "scope_widgets.hpp"
#include "genfill_review.hpp"
#include "export_sheet.hpp"
#include "source_panel.hpp"
#include "log_panel.hpp"
#include "queue_window.hpp"
#include "rudra/deliver/queue.hpp"
#include "rudra/platform/process.hpp"
#include "rudra/media/video_probe.hpp"

TEST(AppSourceInspection, ReportsTagsAndClearsWarningsWhenSourceChanges) {
    rudra::app::SourcePanel panel;
    auto* label = panel.findChild<QLabel*>("sourceInspection");
    ASSERT_NE(label, nullptr);
    rudra::VideoStreamInfo stream;
    stream.width = 1920;
    stream.height = 1080;
    stream.color_range = "tv";
    stream.color_transfer = "smpte2084";
    panel.inspect_source(true, true, stream);
    EXPECT_TRUE(label->text().contains("1920 x 1080"));
    EXPECT_TRUE(label->text().contains("not reported"));
    EXPECT_TRUE(label->text().contains("Limited range"));
    EXPECT_TRUE(label->text().contains("HDR source detected"));
    stream.color_range = "pc";
    stream.color_transfer = "bt709";
    panel.inspect_source(true, true, stream);
    EXPECT_FALSE(label->text().contains("Limited range"));
    EXPECT_FALSE(label->text().contains("HDR source detected"));
    panel.inspect_source(true, true, {});
    EXPECT_TRUE(label->text().contains("unavailable"));
    panel.inspect_source(false, false, {});
    EXPECT_TRUE(label->text().contains("Open a source"));
}

// 1.3.3 (from 1.5 Step 5): the Source panel suggests a curve from what the tags can say, and why.
TEST(AppSourceInspection, SuggestsASourceCurveFromTheTags) {
    rudra::app::SourcePanel panel;
    auto* label = panel.findChild<QLabel*>("sourceInspection");
    ASSERT_NE(label, nullptr);
    rudra::VideoStreamInfo stream;
    stream.width = 1920;
    stream.height = 1080;
    stream.color_transfer = "bt709";
    panel.inspect_source(true, true, stream);
    EXPECT_TRUE(label->text().contains("Suggested Source: BT.1886 shoulder")) << label->text().toStdString();
    EXPECT_TRUE(label->text().contains("choose ACES"));
    stream.color_transfer = "smpte2084";
    panel.inspect_source(true, true, stream);
    EXPECT_FALSE(label->text().contains("Suggested Source"));
    rudra::StillColour colour;
    colour.tagged = true;
    colour.tag = "srgb";
    panel.inspect_source(true, false, {}, colour);
    EXPECT_TRUE(label->text().contains("Suggested Source: sRGB")) << label->text().toStdString();
    colour.tag = "cicp";
    colour.cicp_transfer = 18;
    panel.inspect_source(true, false, {}, colour);
    EXPECT_TRUE(label->text().contains("HLG"));
    EXPECT_FALSE(label->text().contains("Suggested Source"));
    colour.cicp_transfer = 13;
    panel.inspect_source(true, false, {}, colour);
    EXPECT_TRUE(label->text().contains("Suggested Source: sRGB"));
    rudra::StillColour untagged;   // read, and carrying no colour tag: video frames
    panel.inspect_source(true, false, {}, untagged);
    EXPECT_TRUE(label->text().contains("Suggested Source: BT.1886 shoulder")) << label->text().toStdString();
    panel.inspect_source(true, false, {}, std::nullopt);   // not read yet: nothing suggested (PR #112 review)
    EXPECT_TRUE(label->text().contains("not available for this frame yet"));
    EXPECT_FALSE(label->text().contains("Suggested Source")) << label->text().toStdString();
}

// 1.3 (23 Nov 2026): the Source panel says whether a limited-range movie actually holds detail above
// white (probe_source_whites), not only that such detail would be clipped.
TEST(AppSourceInspection, SaysWhetherTheMovieHasDetailAboveWhite) {
    rudra::app::SourcePanel panel;
    auto* label = panel.findChild<QLabel*>("sourceInspection");
    ASSERT_NE(label, nullptr);
    rudra::VideoStreamInfo stream;
    stream.width = 1920;
    stream.height = 1080;
    stream.color_range = "tv";
    rudra::SourceWhiteProbe found;
    found.measured = true;
    found.frames = 8;
    found.samples = 1000000;
    found.above = 2500;
    found.max_code = 251;
    panel.inspect_source(true, true, stream, {}, found);
    EXPECT_TRUE(label->text().contains("with detail above white")) << label->text().toStdString();
    EXPECT_TRUE(label->text().contains("0.25 %"));
    EXPECT_TRUE(label->text().contains("Keep super-whites"));
    rudra::SourceWhiteProbe none;
    none.measured = true;
    none.frames = 8;
    none.samples = 1000000;
    none.max_code = 235;
    panel.inspect_source(true, true, stream, {}, none);
    EXPECT_TRUE(label->text().contains("nothing is lost at decode")) << label->text().toStdString();
    panel.inspect_source(true, true, stream);   // not measured yet: the warning as before
    EXPECT_TRUE(label->text().contains("does not mean such detail was detected"));
}

TEST(AppSourceInspection, StillProfileAndFallbackAreExplicitAndPlainText) {
    rudra::app::SourcePanel panel;
    auto* label = panel.findChild<QLabel*>("sourceInspection"); ASSERT_NE(label, nullptr);
    rudra::StillColour colour;
    colour.tagged = true; colour.primaries = rudra::Primaries::P3D65;
    colour.tag = "icc"; colour.profile = "<b>Display P3</b>"; colour.orientation = 6;
    panel.inspect_source(true, false, {}, colour);
    EXPECT_EQ(label->textFormat(), Qt::PlainText);
    EXPECT_TRUE(label->text().contains("Display P3"));
    EXPECT_TRUE(label->text().contains("EXIF orientation 6 applied"));
    colour.recognised = false;
    panel.inspect_source(true, false, {}, colour);
    EXPECT_TRUE(label->text().contains("not one RUDRA knows"));
    EXPECT_TRUE(label->text().contains("read as Rec.709"));
    panel.inspect_source(true, false, {}, rudra::StillColour{});
    EXPECT_TRUE(label->text().contains("no colour profile"));
    EXPECT_FALSE(label->text().contains("Display P3"));
    panel.inspect_source(true, true, {});
    EXPECT_FALSE(label->text().contains("no colour profile"));
}

#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <QTextDocumentFragment>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>
#include <cctype>
#include <cmath>
#include <limits>

#include <fstream>
#include <sstream>
#include <optional>
#include <map>
#include <set>

#include <nlohmann/json.hpp>

#include "main_window.hpp"
#include "media_library.hpp"
#include "qc_report.hpp"
#include "model_dialogs.hpp"
#include "live_scan.hpp"
#include "pixel_scan.hpp"
#include "dead_pixels_view.hpp"
#include <QStackedWidget>
#include "system_check.hpp"
#include "rudra/core/view.hpp"
#include "rudra/core/curve_strip.hpp"
#include "rudra/infer/ocio_viewer.hpp"
#ifdef RUDRA_APP_VIEWER
#include "rudra/render/viewer_window.hpp"
#endif
#include "workflow_check.hpp"
#include "startup.hpp"
#include "updates.hpp"
#include "playback.hpp"
#include <QElapsedTimer>
#include "rudra/engine/project.hpp"
#include <QProgressDialog>
#include <QStatusBar>
#include "rudra/deliver/master.hpp"
#include "rudra/deliver/exr.hpp"
#include "region_editor.hpp"
#include "scope_widgets.hpp"
#include "widgets.hpp"
#include "rudra/core/copy_texts.hpp"
#include "rudra/engine/actions.hpp"
#include "theme.hpp"

using nlohmann::json;
using namespace rudra;

namespace {

app::ThemeReport* g_theme = nullptr;

const json& golden() {
    static const json g = [] {
        std::ifstream f(std::string(RUDRA_GOLDEN_DIR) + "/actions/actions.json");
        return json::parse(f);
    }();
    return g;
}

QString qs(std::string_view s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }

std::string id_of(const QAction* a) {
    const QString n = a->objectName();
    return n.startsWith("act:") ? n.mid(4).toStdString() : std::string();
}

// A menu as the spec writes it: ids, "-", ">Title" and "<".
void flatten(const QMenu* m, std::vector<std::string>& out) {
    for (const QAction* a : m->actions()) {
        if (a->property("appOwn").toBool()) continue;   // 1.5 final: View > Simple / Full workspace, Probe; File > Export
        if (a->isSeparator()) out.push_back("-");
        else if (a->menu()) {
            out.push_back(">" + a->menu()->title().toStdString());
            flatten(a->menu(), out);
            out.push_back("<");
        } else if (a->objectName() != "showTips" && a->objectName() != "showDetails" && a->objectName() != "showLog") {   // Help > Show tips, Technical details: the app's own (simple_ui.cpp), not page actions
            out.push_back(id_of(a));
        }
    }
}

// The page's hint as Qt prints the shortcut.
QString hint_text(const std::string& hint) {
    if (hint == "Space") return "Space";
    return QString::fromStdString(hint);
}

}  // namespace

TEST(AppLook, ResolvesFromTheLibrary) {
    ASSERT_NE(g_theme, nullptr);
    EXPECT_TRUE(g_theme->ok()) << g_theme->problems.join("; ").toStdString();
    EXPECT_EQ(g_theme->fonts_loaded.size(), 12);   // Geist and Geist Mono, and Plex for the scope labels
    EXPECT_FALSE(qApp->styleSheet().isEmpty());
}

TEST(AppActions, MenubarIsTheSpec) {
    app::MainWindow w(false);
    const auto menus = w.menuBar()->actions();
    ASSERT_EQ(std::size_t(menus.size()), menu_specs().size());
    for (std::size_t i = 0; i < menu_specs().size(); ++i) {
        const auto& spec = menu_specs()[i];
        const QMenu* m = menus[qsizetype(i)]->menu();
        ASSERT_NE(m, nullptr);
        EXPECT_EQ(m->title(), qs(spec.title));
        std::vector<std::string> got, want;
        flatten(m, got);
        for (auto e : spec.entries) want.emplace_back(e);
        EXPECT_EQ(got, want) << m->title().toStdString();
    }
}

TEST(AppActions, PageMenusLabelsHintsChecks) {
    app::MainWindow w(false);
    for (const auto& gm : golden()["menus"]) {
        for (const auto& item : gm["items"]) {
            if (item.contains("separator")) continue;
            const std::string id = item["act"];
            QAction* a = w.action(id);
            ASSERT_NE(a, nullptr) << id;
            EXPECT_EQ(a->text().toStdString(), std::string(item["label"])) << id;
            if (!item["hint"].is_null()) {
                EXPECT_EQ(a->shortcut().toString(QKeySequence::PortableText), hint_text(item["hint"])) << id;
            }
            EXPECT_EQ(a->isCheckable(), !item["check"].is_null()) << id;
        }
    }
    // One choice of several: the modes, the containers, the zooms.
    for (const char* g : {"mode-all", "container-aces", "zoom-fit"}) {
        ASSERT_NE(w.action(g)->actionGroup(), nullptr) << g;
        EXPECT_TRUE(w.action(g)->actionGroup()->isExclusive()) << g;
    }
    EXPECT_EQ(w.action("preserve")->actionGroup(), nullptr);
}

TEST(AppActions, EveryPageKeyReachesItsAction) {
    app::MainWindow w(false);
    std::map<QString, std::string> owner;   // one owner per key sequence
    for (const auto& spec : action_specs()) {
        for (const QKeySequence& k : w.action(spec.id)->shortcuts()) {
            const QString t = k.toString(QKeySequence::PortableText);
            const auto [it, fresh] = owner.emplace(t, std::string(spec.id));
            EXPECT_TRUE(fresh) << t.toStdString() << " is on " << it->second << " and " << spec.id;
        }
    }
    for (const auto& [key, act] : golden()["keys"].items()) {
        QString t;
        if (key == " ") t = "Space";
        else if (key.size() == 1) t = QString::fromStdString(key).toUpper();
        else t = QString::fromStdString(key);
        ASSERT_TRUE(owner.count(t)) << "key '" << key << "' reaches nothing";
        EXPECT_EQ(owner[t], std::string(act)) << "key '" << key << "'";
    }
}

TEST(AppActions, KeyPressRunsTheAction) {
    app::MainWindow w(false);
    w.show();
    w.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&w));
    QTest::keyClick(&w, Qt::Key_2);
    EXPECT_EQ(w.composite().mode, RecoveryMode::Highlights);
    EXPECT_TRUE(w.action("mode-highlights")->isChecked());
    EXPECT_FALSE(w.action("mode-all")->isChecked());
    QTest::keyClick(&w, Qt::Key_BracketRight);
    EXPECT_FLOAT_EQ(w.composite().strength, 1.1f);
    QTest::keyClick(&w, Qt::Key_P);
    EXPECT_FALSE(w.composite().preserve_outside);
    EXPECT_FALSE(w.action("preserve")->isChecked());
}

TEST(AppActions, HandlersDoWhatThePagesDo) {
    app::MainWindow w(false);
    // nudgeStrength: 0.1 a press, rounded to hundredths, clamped to 0..2.
    for (int i = 0; i < 25; ++i) w.run("strength-up");
    EXPECT_FLOAT_EQ(w.composite().strength, 2.0f);
    for (int i = 0; i < 7; ++i) w.run("strength-down");
    EXPECT_FLOAT_EQ(w.composite().strength, 1.3f);
    for (int i = 0; i < 30; ++i) w.run("strength-down");
    EXPECT_FLOAT_EQ(w.composite().strength, 0.0f);
    w.run("mode-off");
    w.run("preserve");
    EXPECT_EQ(w.composite().mode, RecoveryMode::Off);
    EXPECT_FALSE(w.composite().preserve_outside);
    // reset-recon: mode all, strength 1, preserve on.
    w.run("reset-recon");
    EXPECT_EQ(w.composite().mode, RecoveryMode::All);
    EXPECT_FLOAT_EQ(w.composite().strength, 1.0f);
    EXPECT_TRUE(w.composite().preserve_outside);
    EXPECT_TRUE(w.action("mode-all")->isChecked());
    EXPECT_TRUE(w.action("preserve")->isChecked());
    // setContainer.
    EXPECT_EQ(w.container(), "aces");
    w.run("container-linear");
    EXPECT_EQ(w.container(), "linear");
    EXPECT_TRUE(w.action("container-linear")->isChecked());
    EXPECT_FALSE(w.action("container-aces")->isChecked());
}

TEST(AppActions, FTriggersFitButStillTypesInTextFields) {
    app::MainWindow w(false);
    w.show();
    w.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&w));
    if (!w.action("zoom-fit")->isEnabled()) GTEST_SKIP() << "this build has no viewer, so nothing to fit";
    int fits = 0;
    QObject::connect(w.action("zoom-fit"), &QAction::triggered, &w, [&] { ++fits; });
    EXPECT_EQ(w.action("zoom-fit")->shortcut(), QKeySequence(Qt::Key_F));
    QTest::keyClick(&w, Qt::Key_F);
    EXPECT_EQ(fits, 1);
    auto* name = w.findChild<QLineEdit*>("renderName");
    ASSERT_NE(name, nullptr);
    name->setText("");
    name->setFocus();
    QTest::keyClick(name, Qt::Key_F);
    EXPECT_EQ(name->text(), "f");
    EXPECT_EQ(fits, 1);
}

TEST(AppActions, EnabledAsThePageEnablesThem) {
    app::MainWindow w(false);
    w.refresh_enabled();
    // No frames: refreshMenu turns these off.
    for (const char* id : {"close", "first", "prev", "next", "last", "play", "master", "undo", "redo",
                           "copy-metrics", "copy-scopes", "copy-delivery", "remeasure"})
        EXPECT_FALSE(w.action(id)->isEnabled()) << id;
    for (const char* id : {"open", "mode-all", "preserve", "strength-up", "reset-recon", "container-aces",
                           "shortcuts", "about", "open-package", "quit"})
        EXPECT_TRUE(w.action(id)->isEnabled()) << id;
    // What waits on a later step says so.
    EXPECT_TRUE(w.action("rail-left")->isEnabled());
    // Step 11 made the last of the page's actions live: none waits on a
    // later step; the only ones off are the viewer's, in a window without one.
    for (const auto& spec : action_specs()) {
        const QString why = w.pending_reason(spec.id);
        if (spec.id == "reopen-session") {   // off until a run has left a session to reopen
            EXPECT_EQ(why, "No earlier session was saved.");
            continue;
        }
        EXPECT_TRUE(why.isEmpty() || why == "This build has no viewer.") << spec.id << ": " << why.toStdString();
    }
    for (const char* id : {"master", "copy-metrics", "copy-scopes", "copy-delivery", "models", "recent-clear"})
        EXPECT_TRUE(w.pending_reason(id).isEmpty()) << id;
    // A disabled action does not run from its key either.
    w.run("undo");
    EXPECT_EQ(w.session().undo_depth(), 0u);
}

TEST(AppSession, UndoAndRedoThroughTheMenus) {
    app::MainWindow w(false);
    w.run("strength-up");
    w.run("mode-shadows");
    w.refresh_enabled();
    EXPECT_TRUE(w.action("undo")->isEnabled());
    EXPECT_FALSE(w.action("redo")->isEnabled());
    w.action("undo")->trigger();
    EXPECT_EQ(w.composite().mode, RecoveryMode::All);
    EXPECT_TRUE(w.action("mode-all")->isChecked());
    EXPECT_TRUE(w.action("redo")->isEnabled());   // refreshed after the change
    w.action("undo")->trigger();
    EXPECT_FLOAT_EQ(w.composite().strength, 1.0f);
    EXPECT_FALSE(w.action("undo")->isEnabled());
    w.action("redo")->trigger();
    w.action("redo")->trigger();
    EXPECT_EQ(w.session().grade.mode, "shadows");
    EXPECT_FLOAT_EQ(w.composite().strength, 1.1f);
    // Region EV reset is live now, and undoable.
    w.session().region_press(0, 0.0);
    w.session().region_move(50.0, false);
    w.session().region_release();
    EXPECT_DOUBLE_EQ(w.session().grade.regions[0].ev, 0.5);
    w.run("reset-regions");
    EXPECT_DOUBLE_EQ(w.session().grade.regions[0].ev, 0.0);
    w.run("undo");
    EXPECT_DOUBLE_EQ(w.session().grade.regions[0].ev, 0.5);
    // The wipe key is the session's.
    w.run("wipe");
    ASSERT_TRUE(w.session().wipe.has_value());
    EXPECT_TRUE(w.action("wipe")->isChecked());
}

// ---- step 4: the layout of the page -------------------------------------

namespace {

const json& layout() {
    static const json g = [] {
        std::ifstream f(std::string(RUDRA_GOLDEN_DIR) + "/layout/layout.json");
        return json::parse(f);
    }();
    return g;
}

// textContent with whitespace collapsed, as the golden records it.
QString norm(QString t) {
    if (t.contains('<')) t = QTextDocumentFragment::fromHtml(t).toPlainText();
    for (QChar& c : t)
        if (c.isSpace() || c == QChar(0x200A)) c = ' ';
    return t.simplified();
}

// A widget of one of the app's own classes by name (they have no Q_OBJECT).
template <class T>
T* find(const QWidget& w, const QString& name) {
    return dynamic_cast<T*>(w.findChild<QWidget*>(name));
}

// The page's ids the native window has no widget for, and why.
const std::map<std::string, std::string> kNotWidgets = {
    {"log", "1.5: the page's Log card is the Log panel along the bottom of the window (logPanel, its lines logView)"},
    {"menubar", "the Qt menubar (its box is checked with the frame)"},
    {"gl", "the viewer draws with QRhi in its own window (ADR-010)"},
    {"plate", "the viewer's own window"},
    {"plateLabel", "drawn over the picture by the viewer: step 7"},
    {"plateHint", "drawn over the picture by the viewer: step 7"},
    {"peakBadge", "drawn over the picture by the viewer: step 7"},
    {"fcLegend", "drawn over the picture by the viewer: step 7"},
    {"probeBox", "the floating probe: step 7"},
    {"scrubHead", "painted by the scrub bar"},
};
// Texts that are the machine's, not the page's (the harness has no model).
const std::set<std::string> kLiveText = {"ckpt", "log", "menubar", "device"};

struct Window {
    app::MainWindow w{false};
    explicit Window(const std::string& state) {
        w.resize(1600, 1000);
        w.show();
        (void)QTest::qWaitForWindowExposed(&w);
        if (state == "simple") w.findChild<QPushButton*>("wsSimple")->click();
        if (state == "rails_hidden")
            for (const char* a : {"rail-left", "rail-right", "scopes"}) w.run(a);
        if (state == "tab_grade") w.findChild<QPushButton*>("tabGrade")->click();
        if (state == "tab_deliver") w.findChild<QPushButton*>("tabDeliver")->click();
        QApplication::processEvents();
    }
    QWidget* get(const std::string& id) const { return w.findChild<QWidget*>(QString::fromStdString(id)); }
    bool shown(const QWidget* x) const { return x && x->isVisibleTo(&w) && x->width() > 0 && x->height() > 0; }
    std::array<int, 4> box(const QWidget* x) const {
        const QPoint p = x->mapTo(&w, QPoint(0, 0));
        return {p.x(), p.y(), x->width(), x->height()};
    }
};

}  // namespace

TEST(AppLayout, EveryPageElementHasItsWidget) {
    Window win("full");
    for (const auto& [id, e] : layout()["states"]["full"]["ids"].items()) {
        if (kNotWidgets.count(id)) continue;
        EXPECT_NE(win.get(id), nullptr) << "no widget named " << id;
    }
}

// Where the Pro boards put a page element somewhere else, and why.
const std::map<std::string, std::string> kProPlaced = {
    // 1.5 final (second design audit, 5 Dec 2026): the viewer's pill (Wipe, SDR, HDR only, Exposure) under the picture;
    // the full bar over it is the pill's ⋯ (View > All viewer controls). Full's strip is one row: Play, no frame steps.
    {"viewMode", "1.5 final, second audit: the pill's Wipe / SDR / HDR only; RUDRA | Baseline in All viewer controls"},
    {"wipeBtn", "1.5 final, second audit: the pill's Wipe"},
    {"zoomSeg", "1.5 final, second audit: double-click fits, All viewer controls has Fit and 1:1"},
    {"btnPrev", "1.5 final, second audit: Left; Full's strip is the timecode, Play and the filmstrip"},
    {"btnNext", "1.5 final, second audit: Right; Full's strip is the timecode, Play and the filmstrip"},
    {"srcInfo", "1.5: Simple's timeline bar; Full has the shot in the toolbar and the frame beside the timecode"},
    {"btnMaster", "on the Deliver tab (the board's Delivery inspector), and the toolbar's Export sheet"},
    {"btnReprocess", "on the Deliver tab, beside Master EXR"},
    {"renderDir", "the Render card of the Deliver tab"},
    {"renderMode", "the Render card of the Deliver tab"},
    {"renderName", "the Render card of the Deliver tab"},
    {"renderStart", "the Render card of the Deliver tab"},
    {"measA", "the This frame card's rows arrive with the first measurement"},
    {"ckpt", "the sidebar's model card (the toolbar's machine pill stays when the sidebar hides)"},
    {"itabs", "the toolbar's segmented tabs, which stay when the inspector hides"},
    {"tabRec", "the toolbar's segmented tabs"},
    {"tabGrade", "the toolbar's segmented tabs"},
    {"tabDeliver", "the toolbar's segmented tabs"},
    {"measB", "the This frame card's rows arrive with the first measurement"},
    {"anchorHint", "1.2.6: a Deliver switch's line is its tooltip (user feedback: too much text)"},
    // 1.2.6 (user feedback: a cleaner UI, no function lost): one click away, not gone.
    {"log", "1.5: the Log panel along the bottom (logView), folded to its bar until opened (a click or Ctrl+L)"},
    {"preserve", "1.2.6: in the Reconstruction card's More \u25b8"},
    {"preserveHint", "1.2.6: in the Reconstruction card's More \u25b8, and its line is its tooltip"},
    {"probePanel", "1.2.6: the Probe card shows while Probe is on or a pixel is read"},
    {"probeXY", "1.2.6: the Probe card shows while Probe is on or a pixel is read"},
    {"probeNits", "1.2.6: the Probe card shows while Probe is on or a pixel is read"},
    {"probeDelta", "1.2.6: the Probe card shows while Probe is on or a pixel is read"},
    {"probeSrc", "1.2.6: the Probe card shows while Probe is on or a pixel is read"},
    {"probeBase", "1.2.6: the Probe card shows while Probe is on or a pixel is read"},
    {"probeModel", "1.2.6: the Probe card shows while Probe is on or a pixel is read"},
    {"probeMask", "1.2.6: the Probe card shows while Probe is on or a pixel is read"},
    {"viewLayer", "1.2.6: in the viewer's Overlays \u25be panel"},
    {"changesBtn", "1.2.6: in the viewer's Overlays \u25be panel"},
    {"inventedBtn", "1.2.6: in the viewer's Overlays \u25be panel"},
    {"shots", "1.2.6: the Media panel's clips (mediaClips) in their place"},
    {"shotCount", "1.2.6: the Media panel's count (mediaBinCount)"},
    {"dropzone", "1.2.6: the Media panel takes a drop; its + imports"},
    {"collections", "1.2.6: the Media panel's smart bins"},
    {"colHighlights", "1.2.6: the Media panel's smart bins"},
    {"colShadows", "1.2.6: the Media panel's smart bins"},
    {"colDelivered", "1.2.6: the Media panel's smart bins"},
    {"seq", "1.2.6: the Media panel's + (Import)"},
    {"seqPath", "1.2.6: the Media panel's + (Import)"},
    {"seqOpen", "1.2.6: the Media panel's + (Import)"},
    {"framesEmpty", "1.2.6: the Media panel's empty bin"},
    {"browseBtn", "1.2.6: the Media panel's + (Import)"},
    {"chromaHint", "1.2.6: a Deliver switch's line is its tooltip (user feedback: too much text)"},
    // 1.5 final (4 Dec 2026, design audit approved by Ahmed): one toolbar; these are in the menus (AppLayout.OneToolbarAndOneBlueButton).
    {"device", "1.5 final: the machine pill is Help > Check this computer's"},
    {"lamp", "1.5 final: the machine pill is Help > Check this computer's"},
    {"iHelp", "1.5 final: Help > Keyboard shortcuts (?)"},
    {"iScopes", "1.5 final: Window > Scopes (S)"},
    {"probeBtn", "1.5 final: View > Probe"},
    {"wsFull", "1.5 final: View > Full workspace"},
    {"wsSimple", "1.5 final: View > Simple workspace"},
    {"wsswitch", "1.5 final: View > Simple workspace / Full workspace"},
    {"guideBtn", "1.5 final: in the viewer pill's Overlays \u25be panel (Framing)"},
    {"zoomVal", "1.5 final: the zoom is on Fit and 1:1's tooltip; the pill keeps to one line"},
};
// The page's panel labels as the boards name their sections and cards.
const std::map<std::string, std::string> kProLabels = {{"Media", "Shots"}, {"Frame", "This frame"}};

TEST(AppLayout, ShownAndHiddenAsThePageIsInEveryState) {
    for (const auto& [state, snap] : layout()["states"].items()) {
        // The page's Simple (scopes and notes hidden) became Look, Check, Deliver
        // (29 Oct 2026): AppSimple tests it.
        if (state == "simple") continue;
        // 1.2.6: no Grade tab; its Region EV is a fold in Reconstruct (AppLayout.RegionEvIsInReconstruct).
        if (state == "tab_grade") continue;
        Window win(state);
        for (const auto& [id, e] : snap["ids"].items()) {
            if (kNotWidgets.count(id) || kProPlaced.count(id)) continue;
            QWidget* x = win.get(id);
            if (!x) continue;
            EXPECT_EQ(win.shown(x), e["shown"].get<bool>()) << state << ": " << id;
        }
        // The page's panel labels: each is a section, a card head or a label
        // of the window, shown where the page shows it (the scopes' with the
        // scopes, Region EV with the Grade tab).
        for (const auto& l : snap["panel_labels"]) {
            const std::string page = l["text"];
            const auto it = kProLabels.find(page);
            const QString want = QString::fromStdString(it == kProLabels.end() ? page : it->second);
            bool any = false, shown = false;
            for (QLabel* q : win.w.findChildren<QLabel*>())
                if (norm(q->text()) == want) {
                    any = true;
                    shown = shown || win.shown(q);
                }
            EXPECT_TRUE(any) << state << ": no label " << want.toStdString();
            if (page == "Region EV" || page == "Waveform" || page == "Histogram" || page == "Vectorscope") {
                EXPECT_EQ(shown, l["shown"].get<bool>()) << state << ": " << page;
            }
        }
        std::vector<std::pair<std::string, bool>> nwant, ngot;
        for (const auto& l : snap["notes"]) nwant.emplace_back(l["text"], l["shown"]);
        // In the page's order: the Reconstruct, Grade and Deliver panels.
        for (QLabel* l : win.w.findChild<QWidget*>("ipanels")->findChildren<QLabel*>())
            if (l->property("role").toString() == "note-p") ngot.emplace_back(norm(l->text()).toStdString(), win.shown(l));
        ASSERT_EQ(ngot.size(), nwant.size()) << state;
        for (std::size_t i = 0; i < ngot.size(); ++i) {
            // 1.2.6: the long notes under the Reconstruct and Grade cards are those cards' tooltips
            if (i < 2) { EXPECT_FALSE(ngot[i].second) << state << ": note " << i; }
            else { EXPECT_EQ(ngot[i].second, nwant[i].second) << state << ": note " << i; }
            if (i < 2) { EXPECT_EQ(ngot[i].first, nwant[i].first) << state << ": note " << i; }   // the Deliver note is the board's
        }
    }
}

// 1.2.6 (18 Nov 2026, user feedback): the Grade tab is gone. Region EV grades the analytic route
// only, so it is a fold at the end of Reconstruct, shown on that route; "grade" opens it.
TEST(AppLayout, RegionEvIsInReconstruct) {
    QSettings().clear();
    app::MainWindow w(false);
    w.resize(1600, 1000);
    w.show();
    EXPECT_TRUE(w.findChild<QPushButton*>("tabGrade")->isHidden());
    auto* fold = w.findChild<QPushButton*>("recRegionEv");
    ASSERT_NE(fold, nullptr);
    auto* box = w.findChild<QWidget*>("recRegionEvBox");
    ASSERT_NE(box, nullptr);
    EXPECT_TRUE(box->isAncestorOf(w.findChild<QLabel*>("regionCount")));
    EXPECT_TRUE(w.findChild<QWidget*>("recAnalytic")->isAncestorOf(fold));
    EXPECT_FALSE(fold->isChecked());
    w.show_tab("grade");
    EXPECT_EQ(w.shown_tab(), "rec");
    EXPECT_TRUE(fold->isChecked());
    EXPECT_TRUE(box->isVisible());
    EXPECT_TRUE(fold->isVisible());   // the analytic route (no learned model here)
}

// The words the Pro boards changed on purpose (the Studio page's are in the
// golden); everything else is still the page's word for word.
const std::map<std::string, std::string> kProWords = {
    {"seqOpen text", "Open"},                                     // the sidebar's field: "Open"
    {"seqPath title", "A folder of frames, read where it sits: nothing is copied."},   // no server behind it
    {"seqPath placeholder", "Open a folder of frames\u2026"},     // the board's search field
    {"iMedia title", "Show or hide the sidebar"},                 // the toolbar's sidebar toggle
    {"wsSimple title", "Look, Check, Deliver: the controls most shots need"},   // Simple, 29 Oct 2026
    // The pipeline strip says what the input is read as (Source display, 28 Oct 2026 review) and what the
    // analytic master is (32-bit float EXR, not half).
    {"pipeIn text", "Rec.709 \u00b7 BT.1886 shoulder"},   // 1.3.3: the default Source
    {"pipeMaster text", "ACES 2065-1 EXR, float32"},
    // 1.5 (4 Dec 2026, Ahmed): no import of a folder of frames; one Import for videos, images and sequences.
    {"shotSub text", "Drop or import a video, image or sequence"},
};
// The Signal card's rows the 28 Oct 2026 review reworded: RUDRA's white convention said as such.
const std::map<std::string, std::string> kProFields = {{"White", "1.0 = 203 nits"}};   // 1.2.6: short (the rest on hover)

std::string pro_or(const std::string& key, const std::string& page) {
    const auto it = kProWords.find(key);
    return it == kProWords.end() ? page : it->second;
}

TEST(AppLayout, TheWordsAreThePages) {
    Window win("full");
    const auto& snap = layout()["states"]["full"];
    for (const auto& [id, e] : snap["ids"].items()) {
        QWidget* x = win.get(id);
        if (!x || kNotWidgets.count(id) || kLiveText.count(id)) continue;
        if (!e["buttons"].is_null()) {
            if (id == "zoomSeg") {   // 1.2.6: "1:1", not a second "100%" beside the zoom readout
                EXPECT_EQ(find<app::Seg>(win.w, "zoomSeg")->button("actual")->text(), "1:1");
                continue;
            }
            std::vector<std::string> got;
            for (auto* b : x->findChildren<QPushButton*>(QString(), Qt::FindDirectChildrenOnly))
                if (!b->isHidden()) got.push_back(norm(b->text()).toStdString());   // Simple's Check tab is hidden in Full
            auto want = e["buttons"].get<std::vector<std::string>>();
            if (id == "itabs") {
                std::erase(want, std::string("Grade"));   // 1.2.6: Region EV is in Reconstruct
                want.push_back("Queue");                  // 1.3: the Batch tab, beside Reconstruct and Deliver
            }
            EXPECT_EQ(got, want) << id;
            continue;
        }
        if (e["text"].is_null()) continue;
        QString text;
        if (auto* l = qobject_cast<QLabel*>(x)) text = l->text();
        else if (auto* b = qobject_cast<QAbstractButton*>(x)) text = b->text();
        else continue;   // a container: its children are checked on their own
        EXPECT_EQ(norm(text).toStdString(), pro_or(id + " text", e["text"].get<std::string>())) << id;
    }
    for (const auto& [id, title] : snap["titles"].items()) {
        QWidget* x = win.get(id);
        if (!x) continue;
        EXPECT_EQ(x->toolTip().toStdString(), pro_or(id + " title", title.get<std::string>())) << id;
    }
    for (const auto& [id, ph] : snap["placeholders"].items())
        EXPECT_EQ(win.w.findChild<QLineEdit*>(QString::fromStdString(id))->placeholderText().toStdString(),
                  pro_or(id + " placeholder", ph.get<std::string>())) << id;
    // The page's toolbar labels (Compare, Layer, Zoom): the board's compare
    // bar has none, its segments name themselves.
    for (QLabel* l : win.w.findChildren<QLabel*>())
        EXPECT_NE(l->property("role").toString(), "vlabel") << l->text().toStdString();
    EXPECT_FALSE(snap["toolbar_labels"].empty());
    for (const auto& c : snap["checks"]) {
        auto* row = find<app::CheckRow>(win.w, QString::fromStdString(c["id"].get<std::string>()));
        ASSERT_NE(row, nullptr) << c["id"];
        EXPECT_EQ(row->label()->text().toStdString(), c["label"].get<std::string>());
        EXPECT_EQ(row->hint()->text().toStdString(), c["hint"].get<std::string>());
        EXPECT_EQ(row->on(), c["on"].get<bool>()) << c["id"];
    }
    for (const auto& ic : snap["icon_titles"]) {
        auto* b = find<app::IconButton>(win.w, QString::fromStdString(ic["id"].get<std::string>()));
        ASSERT_NE(b, nullptr);
        EXPECT_EQ(b->toolTip().toStdString(), pro_or(ic["id"].get<std::string>() + " title", ic["title"].get<std::string>()));
        EXPECT_EQ(b->on(), ic["on"].get<bool>()) << ic["id"];
    }
    // The sliders: label, value, unit and the page's range in its steps.
    const auto& sl = snap["sliders"];
    auto* strength = win.w.findChild<QSlider*>("strength");
    auto* peak = win.w.findChild<QSlider*>("peak");
    EXPECT_EQ(sl[0]["value"], win.w.findChild<QLabel*>("strengthVal")->text().toStdString());
    EXPECT_EQ(sl[1]["value"], win.w.findChild<QLabel*>("peakVal")->text().toStdString());
    EXPECT_DOUBLE_EQ(strength->minimum() / 20.0, std::stod(sl[0]["min"].get<std::string>()));
    EXPECT_DOUBLE_EQ(strength->maximum() / 20.0, std::stod(sl[0]["max"].get<std::string>()));
    EXPECT_DOUBLE_EQ(1 / 20.0, std::stod(sl[0]["step"].get<std::string>()));
    EXPECT_DOUBLE_EQ(peak->minimum() / 2.0, std::stod(sl[1]["min"].get<std::string>()));
    EXPECT_DOUBLE_EQ(peak->maximum() / 2.0, std::stod(sl[1]["max"].get<std::string>()));
    // Fields.
    std::vector<std::vector<std::string>> fwant, fgot;
    for (const auto& f : snap["fields"]) {
        auto row = f.get<std::vector<std::string>>();
        if (const auto it = kProFields.find(row[0]); it != kProFields.end()) row[1] = it->second;
        fwant.push_back(row);
    }
    for (QWidget* f : win.w.findChildren<QWidget*>()) {
        if (f->property("role").toString() != "field") continue;
        const auto labels = f->findChildren<QLabel*>();
        fgot.push_back({labels[0]->text().toStdString(), labels[1]->text().toStdString()});
    }
    EXPECT_EQ(fgot, fwant);
}

// The frame is the Pro board's ("Pro direction: main window"): the unified
// toolbar across the top, the 240 px sidebar, the 320 px inspector, and in
// the middle the badges, the viewer, the 30 px colour pipeline and the 68 px
// timeline (the Studio redesign: the compare line shows only when it has
// something to say); a rail that is hidden gives its width to
// the viewer.
TEST(AppLayout, TheFrameIsTheProBoards) {
    for (const std::string state : {"full", "rails_hidden"}) {   // Simple's frame: AppSimple
        Window win(state);
        auto box = [&](const char* id) {
            QWidget* x = win.get(id);
            EXPECT_NE(x, nullptr) << id;
            return x ? win.box(x) : std::array<int, 4>{};
        };
        const auto mb = win.box(win.w.menuBar());
        const auto tb = box("toolbar"), side = box("railLeft"), centre = box("centre"), insp = box("railRight");
        const auto tools = box("viewerTools"), viewer = box("viewer"), pipe = box("pipe"), time = box("transport");
        const int W = win.w.centralWidget()->width();
        EXPECT_EQ(tb[1], mb[1] + mb[3]) << state;
        EXPECT_EQ(tb[3], 52) << state;
        EXPECT_EQ(tb[2], W) << state;
        const bool rails = state != "rails_hidden";
        // The scopes' own column beside the viewer (29 Oct 2026), 300 wide when shown.
        const int dock = win.shown(win.get("scopesDock")) ? 300 : 0;
        if (dock) { EXPECT_EQ(box("scopesDock")[0], centre[0] + centre[2]) << state; }
        EXPECT_EQ(win.shown(win.get("railLeft")), rails) << state;
        EXPECT_EQ(win.shown(win.get("railRight")), rails) << state;
        if (rails) {
            EXPECT_EQ(side[2], 240) << state;   // 1.5 final, second audit: the Photos sidebar (the full panel: 264)
            EXPECT_EQ(side[0], 0) << state;
            EXPECT_EQ(insp[2], 320) << state;
            EXPECT_EQ(insp[0] + insp[2], W) << state;
            EXPECT_EQ(centre[0], 240) << state;
            EXPECT_EQ(centre[2], W - 240 - 320 - dock) << state;
        } else {
            EXPECT_EQ(centre[0], 0) << state;
            EXPECT_EQ(centre[2], W - dock) << state;
        }
        EXPECT_EQ(side[1], tb[1] + 52) << state;
        // 1.2.6: 52 on one row; when the badges and the view controls do not fit side by side
        // (the scopes open at 1600 px), the controls take a second row instead of being cut.
        const auto hud0 = box("hud"), hdr0 = box("hdrBadge");
        const bool one_row = hud0[1] < hdr0[1] + hdr0[3];
        if (one_row) { EXPECT_EQ(tools[3], 52) << state; }
        else { EXPECT_GT(tools[3], 52) << state; }
        EXPECT_FALSE(win.shown(win.get("compareBar"))) << state;   // nothing measured: no line, no gap for one
        EXPECT_EQ(viewer[1], tools[1] + tools[3]) << state;
        EXPECT_EQ(pipe[1], viewer[1] + viewer[3]) << state;
        EXPECT_EQ(pipe[3], 30) << state;
        EXPECT_EQ(time[1], pipe[1] + pipe[3]) << state;
        EXPECT_EQ(time[3], 68) << state;   // the Studio redesign: the controls and the ruler (was 88)
        EXPECT_EQ(time[1] + time[3], centre[1] + centre[3]) << state;
        // The compare bar sits in the middle of the surround when the badges
        // leave it room, and between them always.
        // 1.5 final, second audit: the pill, centred under the picture; the bar over it only with All viewer controls.
        {
            const auto pill = box("viewerPill");
            EXPECT_TRUE(win.shown(win.get("viewerPill"))) << state;
            EXPECT_LE(std::abs((pill[0] + pill[2] / 2) - (viewer[0] + viewer[2] / 2)), 2) << state;
            EXPECT_LE(pill[1] + pill[3], viewer[1] + viewer[3]) << state;
            EXPECT_FALSE(win.shown(win.get("hud"))) << state;
        }
        const auto hud = box("hud"), hdr = box("hdrBadge"), cll = box("cllBadgeWrap");
        if (win.shown(win.get("hud")) && (!rails || !one_row)) { EXPECT_LE(std::abs((hud[0] + hud[2] / 2) - (tools[0] + tools[2] / 2)), 2) << state; }
        if (!win.shown(win.get("hud"))) {
        } else if (one_row) {
            EXPECT_GE(hud[0], hdr[0] + hdr[2]) << state;
            EXPECT_LE(hud[0] + hud[2], cll[0]) << state;
        } else {
            EXPECT_GE(hud[1], hdr[1] + hdr[3]) << state;   // under the badges, inside the strip
            EXPECT_LE(hud[1] + hud[3], tools[1] + tools[3]) << state;
            EXPECT_GE(hud[0], tools[0]) << state;
            EXPECT_LE(hud[0] + hud[2], tools[0] + tools[2]) << state;
        }
        // Nothing in the strip is drawn narrower than it asks to be (its text would be cut).
        for (auto* b : win.get("hud")->findChildren<QPushButton*>())
            if (b->isVisibleTo(&win.w)) { EXPECT_GE(b->width(), b->sizeHint().width()) << state << " " << b->text().toStdString(); }
    }
}

TEST(AppLayout, ShellControlsDoWhatShellJsDoes) {
    Window win("full");
    auto& w = win.w;
    // Workspace: Simple hides the scopes and the notes, and the Scopes icon goes off.
    w.findChild<QPushButton*>("wsSimple")->click();
    EXPECT_EQ(w.workspace(), "simple");
    EXPECT_FALSE(win.shown(win.get("scopes")));
    EXPECT_FALSE(find<app::IconButton>(w, "iScopes")->on());
    w.findChild<QPushButton*>("wsFull")->click();
    EXPECT_TRUE(win.shown(win.get("scopes")));
    // The icon rail drives the Window menu's actions, so their checks follow.
    find<app::IconButton>(w, "iMedia")->click();
    EXPECT_FALSE(win.shown(win.get("railLeft")));
    EXPECT_FALSE(w.action("rail-left")->isChecked());
    find<app::IconButton>(w, "iMedia")->click();
    EXPECT_TRUE(win.shown(win.get("railLeft")));
    // A menu item for a control on a hidden tab brings the tab forward.
    w.show_tab("grade");
    w.menuBar()->actions()[4 - 1]->menu()->triggered(w.action("mode-shadows"));   // Reconstruct
    EXPECT_EQ(w.tab(), "rec");
    // The controls move the session, and the session moves them.
    find<app::Seg>(w, "mode")->button("highlights")->click();
    EXPECT_EQ(w.session().grade.mode, "highlights");
    w.run("strength-up");
    EXPECT_EQ(w.findChild<QLabel*>("strengthVal")->text(), "1.10");
    EXPECT_EQ(w.findChild<QSlider*>("strength")->value(), 22);
    w.findChild<QSlider*>("peak")->setValue(5);   // 2.5 EV
    EXPECT_EQ(w.findChild<QLabel*>("peakVal")->text(), "1,148");
    find<app::CheckRow>(w, "preserve")->clicked();
    EXPECT_EQ(w.findChild<QLabel*>("preserveHint")->text(), "raw prediction");
    w.run("container-linear");
    EXPECT_EQ(w.findChild<QLabel*>("containerField")->text().toStdString(), "OpenEXR \u2014 linear Rec.2020");
    EXPECT_EQ(w.findChild<QLabel*>("primariesField")->text(), "Rec.2020");
    w.findChild<QPushButton*>("wipeBtn")->click();
    EXPECT_TRUE(w.session().wipe.has_value());
    find<app::Seg>(w, "viewMode")->button("baseline")->click();
    EXPECT_FALSE(w.session().wipe.has_value());
    EXPECT_EQ(w.session().show, "baseline");
    find<app::Seg>(w, "viewLayer")->button("1")->click();
    EXPECT_EQ(w.session().view_layer, 1);
    EXPECT_TRUE(w.action("view-false-colour")->isChecked());
    // Undo takes the controls back too.
    w.run("undo");
    w.run("undo");
    w.run("undo");
    EXPECT_EQ(w.findChild<QLabel*>("strengthVal")->text(), "1.00");
    EXPECT_EQ(w.findChild<QLabel*>("preserveHint")->text(), "do-no-harm");    // The master exposure (13 Oct 2026): the slider, its label, the master request, the menu, double-click for 0.
    auto* exposure = w.findChild<QSlider*>("exposure");
    ASSERT_NE(exposure, nullptr);
    exposure->setValue(20);
    EXPECT_DOUBLE_EQ(w.session().grade.exposure_ev, 1.0);
    EXPECT_EQ(w.findChild<QLabel*>("exposureVal")->text(), "+1.00");
    EXPECT_DOUBLE_EQ(w.master_request().exposure_ev, 1.0);
    w.run("exposure-down");
    EXPECT_NEAR(w.session().grade.exposure_ev, 2.0 / 3.0, 1e-12);
    EXPECT_EQ(exposure->value(), 13);
    QTest::mouseDClick(exposure, Qt::LeftButton);
    EXPECT_EQ(w.session().grade.exposure_ev, 0.0);
    EXPECT_EQ(exposure->value(), 0);
    // The near-clip detail gain (9 Nov 2026): the slider, its label, the master request, undo.
    auto* detail = w.findChild<QSlider*>("highlightDetail");
    ASSERT_NE(detail, nullptr);
    EXPECT_EQ(detail->value(), 20);   // 1.00: off
    EXPECT_EQ(w.findChild<QLabel*>("highlightDetailVal")->text(), "1.00");
    detail->setValue(36);
    EXPECT_DOUBLE_EQ(w.session().grade.highlight_detail, 1.8);
    EXPECT_EQ(w.findChild<QLabel*>("highlightDetailVal")->text(), "1.80");
    EXPECT_DOUBLE_EQ(w.master_request().highlight_detail, 1.8);
    EXPECT_NE(w.session().params_json().find("\"highlight_detail\":1.8"), std::string::npos);
    w.run("undo");
    EXPECT_DOUBLE_EQ(w.session().grade.highlight_detail, 1.0);
    EXPECT_EQ(detail->value(), 20);
}

// ---- step 6: the panels driven as the page's are, against its golden -------

namespace {

const json& session_golden() {
    static const json g = [] {
        std::ifstream f(std::string(RUDRA_GOLDEN_DIR) + "/session/scripts.json");
        return json::parse(f);
    }();
    return g;
}

void send_mouse(QWidget* target, QEvent::Type type, double x, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    const QPointF local(x, 5.0);
    const QPointF global = target->mapToGlobal(local);
    const Qt::MouseButtons held = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent e(type, local, local, global, Qt::LeftButton, held, mods);
    QApplication::sendEvent(target, &e);
}

// One gesture of the golden, made on the window's own widgets.
void gesture(app::MainWindow& w, const json& op) {
    const std::string k = op[0];
    if (k == "start") return;
    if (k == "mode") {
        find<app::Seg>(w, "mode")->button(QString::fromStdString(op[1].get<std::string>()))->click();
    } else if (k == "preserve") {
        QTest::mouseClick(w.findChild<QWidget*>("preserve"), Qt::LeftButton);
    } else if (k == "strength" || k == "peak") {
        auto* s = w.findChild<QSlider*>(QString::fromStdString(k));
        const double v = std::stod(op[1].get<std::string>());
        const int n = int(std::lround(v * (k == "strength" ? 20.0 : 2.0)));
        if (k == "strength") s->setSliderDown(true);   // the pointerdown
        s->setValue(n);
        if (k == "strength") s->setSliderDown(false);
    } else if (k == "region") {
        auto* ev = find<app::RegionEditor>(w, "regions")->value(op[1].get<int>());
        double x = 5.0;
        const auto mods = op[3].get<bool>() ? Qt::ShiftModifier : Qt::NoModifier;
        send_mouse(ev, QEvent::MouseButtonPress, x);
        for (const auto& dx : op[2]) {
            x += dx.get<double>();
            send_mouse(ev, QEvent::MouseMove, x, mods);
        }
        send_mouse(ev, QEvent::MouseButtonRelease, x);
    } else if (k == "region0") {
        auto* ev = find<app::RegionEditor>(w, "regions")->value(op[1].get<int>());
        const double x = 5.0;
        // A double click: press, release, then the second press as a double click.
        send_mouse(ev, QEvent::MouseButtonPress, x);
        send_mouse(ev, QEvent::MouseButtonRelease, x);
        send_mouse(ev, QEvent::MouseButtonDblClick, x);
        send_mouse(ev, QEvent::MouseButtonRelease, x);
    } else if (k == "act") {
        w.action(op[1].get<std::string>())->trigger();
    } else if (k == "key") {
        const std::string key = op[1];
        Qt::KeyboardModifiers mods = op[2].get<bool>() ? Qt::ShiftModifier : Qt::NoModifier;
        int code = 0;
        if (key == "ArrowLeft") code = Qt::Key_Left;
        else if (key == "ArrowRight") code = Qt::Key_Right;
        else if (key == "Escape") code = Qt::Key_Escape;
        else if (key == " ") code = Qt::Key_Space;
        else if (key == "[") code = Qt::Key_BracketLeft;
        else if (key == "]") code = Qt::Key_BracketRight;
        else if (key.size() == 1 && std::isdigit(static_cast<unsigned char>(key[0]))) code = Qt::Key_0 + (key[0] - '0');
        else if (key.size() == 1 && std::isalpha(static_cast<unsigned char>(key[0]))) {
            code = Qt::Key_A + (std::toupper(static_cast<unsigned char>(key[0])) - 'A');
            if (std::isupper(static_cast<unsigned char>(key[0]))) mods |= Qt::ShiftModifier;   // "P" is Shift+P
        }
        ASSERT_NE(code, 0) << key;
        QTest::keyClick(&w, Qt::Key(code), mods);
    } else {
        FAIL() << "unknown gesture " << k;
    }
    QApplication::processEvents();
}

}  // namespace

TEST(AppPanels, EveryGestureOnTheWidgetsGivesThePagesState) {
    for (const auto& [name, steps] : session_golden()["scripts"].items()) {
        app::MainWindow w(false);
        w.resize(1600, 1000);
        w.show();
        w.activateWindow();
        ASSERT_TRUE(QTest::qWaitForWindowActive(&w));
        w.show_tab("grade");   // the Region EV rows must be laid out to be pressed
        // The page has no source picker: it is the ACES inverse, "unknown"
        // (the app starts on BT.1886 since 13 Oct 2026).
        w.session().grade.source = "unknown";
        QApplication::processEvents();
        int i = 0;
        for (const auto& st : steps) {
            gesture(w, st["op"]);
            const std::string where = name + " step " + std::to_string(i++) + " " + st["op"].dump();
            const Session& s = w.session();
            ASSERT_EQ(s.params_json(), st["params"].get<std::string>()) << where;
            EXPECT_EQ(s.undo_depth(), st["undo"].get<std::size_t>()) << where;
            EXPECT_EQ(s.redo_depth(), st["redo"].get<std::size_t>()) << where;
            if (st["wipe"].is_null()) {
                EXPECT_FALSE(s.wipe.has_value()) << where;
            } else {
                ASSERT_TRUE(s.wipe.has_value()) << where;
                EXPECT_EQ(*s.wipe, st["wipe"].get<double>()) << where;
            }
            // What the panels show.
            const auto& p = st["panel"];
            auto* regions = find<app::RegionEditor>(w, "regions");
            ASSERT_EQ(std::size_t(regions->rows()), p["regions"].size()) << where;
            for (int r = 0; r < regions->rows(); ++r) {
                const auto& g = p["regions"][std::size_t(r)];
                EXPECT_EQ(regions->range(r)->text().toStdString(), g["q"].get<std::string>()) << where;
                EXPECT_EQ(regions->value(r)->text().toStdString(), g["ev"].get<std::string>()) << where;
                EXPECT_EQ(regions->value(r)->property("live").toBool(), g["live"].get<bool>()) << where << " row " << r;
                EXPECT_EQ(regions->row(r)->property("sel").toBool(), g["sel"].get<bool>()) << where << " row " << r;
            }
            EXPECT_EQ(w.findChild<QLabel*>("regionCount")->text().toStdString(), p["regionCount"].get<std::string>()) << where;
            EXPECT_EQ(w.findChild<QLabel*>("strengthVal")->text().toStdString(), p["strengthVal"].get<std::string>()) << where;
            EXPECT_EQ(w.findChild<QLabel*>("peakVal")->text().toStdString(), p["peakVal"].get<std::string>()) << where;
            EXPECT_EQ(w.findChild<QLabel*>("preserveHint")->text().toStdString(), p["preserveHint"].get<std::string>()) << where;
            EXPECT_EQ(find<app::CheckRow>(w, "preserve")->on(), p["preserveOn"].get<bool>()) << where;
            EXPECT_EQ(find<app::Seg>(w, "mode")->on().toStdString(), p["mode"].get<std::string>()) << where;
        }
    }
}

// ---- steps 7 and 8: the probe, the Frame panel and the bars, wired --------

namespace {

// A small frame with clipped highlights, the masks on them, and a residual
// that lifts them: enough for every read-out to have something to say.
void synthetic_frame(app::MainWindow& w) {
    const int W = 96, H = 64;
    PlanarBuffer sdr(3, H, W), residual(3, H, W), hi(1, H, W), sh(1, H, W);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const std::size_t i = std::size_t(y) * W + std::size_t(x);
            const float v = std::min(1.0f, float(x) / float(W - 16));
            for (int c = 0; c < 3; ++c) {
                sdr.plane(c)[i] = std::clamp(v * (c == 0 ? 1.0f : c == 1 ? 0.9f : 0.75f), 0.0f, 1.0f);
                residual.plane(c)[i] = v >= 0.99f ? 0.35f : 0.0f;
            }
            hi.plane(0)[i] = v >= 0.99f ? 1.0f : 0.0f;
            sh.plane(0)[i] = x < 4 ? 1.0f : 0.0f;
        }
    FrameScalars scalars;
    scalars.shadow_weight = 0.87f;
    FrameHeader header;
    header.source_resolution = header.resolution = "96x64";
    header.elapsed_s = 0.25;
    w.present_frame(SdrImage(std::move(sdr)), Fields{std::move(residual), std::move(hi), std::move(sh)}, scalars,
                    ModelConstants{16.0f, 4.0f, -1.0f}, header);
}

std::vector<std::vector<std::string>> rows_of(QWidget* ms) {
    std::vector<std::vector<std::string>> out;
    for (QWidget* r : ms->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (r->property("role").toString() != "ro") continue;
        std::vector<std::string> row;
        for (QLabel* l : r->findChildren<QLabel*>()) row.push_back(l->text().toStdString());
        row.push_back(r->findChildren<QLabel*>()[1]->property("state").toString().toStdString());
        out.push_back(row);
    }
    return out;
}

}  // namespace

TEST(AppDeliver, AutoChoosesForTheShotAndSaysWhy) {
    // 1.5 Step 7: the Auto button, first version (core/auto_settings.hpp has the rules' tests).
    QSettings().clear();
    app::MainWindow w(false);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    auto* autob = w.findChild<QPushButton*>("deliverAuto");
    ASSERT_NE(autob, nullptr);
    EXPECT_EQ(w.run_auto(), "Auto: open a shot first.");
    synthetic_frame(w);   // a ramp whose red reaches white over its last 18 columns: one large clipped area
    w.measure_now();
    ASSERT_NE(w.measurement(), nullptr);
    w.set_deliver("source", "analytic");
    w.set_deliver("output", "movie");
    w.set_deliver("image", "dpx10");
    autob->click();
    auto* note = w.findChild<QLabel*>("deliverAutoNote");
    ASSERT_NE(note, nullptr);
    // Shown by Auto; the Deliver page itself is not the current page here, so isVisibleTo(&w) would be false.
    EXPECT_FALSE(note->isHidden());
    EXPECT_TRUE(note->text().startsWith("Auto: ")) << note->text().toStdString();
    // AI generation is off (the default): the fill is said to help, not switched on.
    EXPECT_TRUE(note->text().contains("AI generation is off")) << note->text().toStdString();
    // 1.5 final: the line is short (the reasons in brackets go); the whole reason is on hover
    EXPECT_FALSE(note->text().contains("(")) << note->text().toStdString();
    EXPECT_TRUE(note->text().contains("analytic")) << note->text().toStdString();
    EXPECT_TRUE(note->toolTip().contains("analytic (not an ACES 2.0 grade)")) << note->toolTip().toStdString();
    EXPECT_EQ(w.deliver_choice().source, "analytic");
    EXPECT_EQ(w.deliver_choice().output, "still");
    EXPECT_EQ(w.deliver_choice().image, "exr32");
    EXPECT_FALSE(w.deliver_choice().ai_fill);
    EXPECT_NE(w.session().source_curve(), SourceCurve::Unknown);
#ifdef RUDRA_HAVE_STILL_DECODE
    // PR #109 review: a folder opened over the shot replaces it without closing it; Auto's line for the old shot goes.
    const auto dir = std::filesystem::temp_directory_path() / "rudra-auto-note-next-shot";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    QImage next(64, 36, QImage::Format_RGB888);
    next.fill(QColor(120, 120, 120));
    ASSERT_TRUE(next.save(QString::fromStdString((dir / "next_0001.png").string())));
    w.open_source(QString::fromStdString(dir.string()), true);
    EXPECT_TRUE(note->isHidden());
    EXPECT_TRUE(note->text().isEmpty()) << note->text().toStdString();
#endif
}

TEST(AppMeasure, TheFramePanelAndBarsShowTheMeasurement) {
    app::MainWindow w(false);
    w.resize(1600, 1000);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    EXPECT_FALSE(w.action("remeasure")->isEnabled());
    synthetic_frame(w);
    w.measure_now();
    const FrameMeasure* m = w.measurement();
    ASSERT_NE(m, nullptr);
    const MetricsText want = metrics_text(m->frame_metrics(), [] {
        FrameHeader h;
        h.source_resolution = h.resolution = "96x64";
        h.elapsed_s = 0.25;
        return h;
    }(), m->coverage.clipped_pct);
    auto expect_rows = [](const std::vector<std::vector<std::string>>& got, const std::vector<MetricRow>& rows) {
        ASSERT_EQ(got.size(), rows.size());
        for (std::size_t i = 0; i < rows.size(); ++i) {
            EXPECT_EQ(got[i][0], rows[i].k);
            EXPECT_EQ(got[i][1], rows[i].v) << rows[i].k;
            EXPECT_EQ(got[i][2], rows[i].u);
            EXPECT_EQ(got[i][3], rows[i].warn ? "warn" : "") << rows[i].k;
        }
    };
    expect_rows(rows_of(w.findChild<QWidget*>("measA")), want.a);
    expect_rows(rows_of(w.findChild<QWidget*>("measB")), want.b);
    EXPECT_EQ(w.findChild<QLabel*>("statusMask")->text().toStdString(), want.status_mask);
    EXPECT_EQ(w.findChild<QLabel*>("statusTime")->text().toStdString(), want.status_time);
    EXPECT_EQ(w.findChild<QLabel*>("srcInfo")->text().toStdString(), want.src_info);
    EXPECT_GT(m->coverage.clipped_pct, 0.0);
    EXPECT_GT(m->measured.metrics.maxcll, 203.0);
    // The clip bar: red for the clipped share, amber after it for the mask.
    auto* bar = find<app::ClipBar>(w, "clipBar");
    ASSERT_TRUE(bar->isVisible());
    EXPECT_NEAR(bar->lost()->width(), bar->width() * std::min(100.0, m->coverage.clipped_pct) / 100.0, 1.0);
    EXPECT_EQ(bar->acted()->x(), bar->lost()->width());
    // The scopes are drawn from it.
    EXPECT_TRUE(find<app::ScopePlot>(w, "wave")->has_data());
    EXPECT_TRUE(find<app::ScopePlot>(w, "hist")->has_data());
    // The pipeline bar: MaxCLL over the view peak warns, a peak above it does not.
    EXPECT_TRUE(w.findChild<QLabel*>("pipeWarn")->isVisible());
    EXPECT_EQ(w.findChild<QLabel*>("pipeWarn")->text().toStdString(),
              pipe_text("aces", 203.0, m->measured.metrics.maxcll, std::nullopt).warn);
    w.session().peak_input(5.0);
    EXPECT_EQ(w.findChild<QLabel*>("viewTransform")->text().toStdString(), "exposure + clip \u00b7 6,496 nits");
    EXPECT_FALSE(w.findChild<QLabel*>("pipeWarn")->isVisible());
    w.run("container-linear");
    EXPECT_EQ(w.findChild<QLabel*>("pipeMaster")->text().toStdString(), "linear Rec.2020 EXR, float32");
    // A grade change measures again, on its own thread, after the grade settles.
    const double before = m->measured.metrics.peak_nits;
    w.run("mode-off");
    // (By value: the new measurement may well sit where the old one was freed.)
    for (int i = 0; i < 500 && !(w.measurement()->measured.metrics.peak_nits < before - 1.0); ++i) QTest::qWait(10);
    ASSERT_LT(w.measurement()->measured.metrics.peak_nits, before - 1.0) << "no new measurement within 5 s";
    EXPECT_EQ(rows_of(w.findChild<QWidget*>("measA"))[2][1],
              metrics_text(w.measurement()->frame_metrics(), std::nullopt, 0).a[2].v);   // Peak, redrawn
}

// The compare line (beta 3): what the model changed against the baseline, how
// much of it shows at this view peak, and a button that raises the peak far
// enough to see it. Changes tints the picture (core/view.cpp, display.frag).
TEST(AppMeasure, TheCompareLineSaysWhatChangedAndRaisesThePeak) {
    app::MainWindow w(false);
    w.resize(1600, 1000);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    auto* line = w.findChild<QLabel*>("compareLine");
    auto* fit = w.findChild<QPushButton*>("compareFit");
    ASSERT_NE(line, nullptr);
    ASSERT_NE(fit, nullptr);
    EXPECT_FALSE(fit->isVisible());
    synthetic_frame(w);
    w.measure_now();
    const FrameMeasure* m = w.measurement();
    ASSERT_NE(m, nullptr);
    const double inf = std::numeric_limits<double>::infinity();
    const CompareText want = compare_text(m->compare, 203.0, inf);
    EXPECT_EQ(line->text().toStdString(), want.line);
    EXPECT_EQ(line->property("state").toString().toStdString(), want.warn ? "warn" : "");
    EXPECT_EQ(fit->isVisible(), want.fit_shown);
    if (want.fit_shown) {
        EXPECT_EQ(fit->text().toStdString(), want.fit_label);
        fit->click();
        EXPECT_DOUBLE_EQ(w.session().peak_ev, want.fit_peak_ev);
        const CompareText after = compare_text(m->compare, w.session().display_nits(), inf);
        EXPECT_EQ(line->text().toStdString(), after.line);
        EXPECT_FALSE(fit->isVisible());
    }
    // Changes: a view setting, not part of the grade or its undo.
    auto* changes = w.findChild<QPushButton*>("changesBtn");
    ASSERT_NE(changes, nullptr);
    const std::string params = w.session().params_json();
    const auto undo = w.session().undo_depth();
    changes->click();
    EXPECT_TRUE(w.session().show_changes);
    EXPECT_TRUE(changes->isChecked());
    EXPECT_EQ(w.session().params_json(), params);
    EXPECT_EQ(w.session().undo_depth(), undo);
    changes->click();
    EXPECT_FALSE(w.session().show_changes);
    // Invented (roadmap 3.5): a layer of its own, and the line becomes its legend.
    auto* invented = w.findChild<QPushButton*>("inventedBtn");
    ASSERT_NE(invented, nullptr);
    invented->click();
    EXPECT_EQ(w.session().view_layer, 3);
    EXPECT_TRUE(invented->isChecked());
    EXPECT_EQ(line->text().toStdString(), support_text(m->support));
    EXPECT_FALSE(fit->isVisible());
    find<app::Seg>(w, "viewLayer")->button("0")->click();   // Image ends it
    EXPECT_FALSE(invented->isChecked());
    invented->click();
    invented->click();                                      // and so does a second click
    EXPECT_EQ(w.session().view_layer, 0);
    EXPECT_EQ(line->text().toStdString(), compare_text(m->compare, w.session().display_nits(), inf).line);
}

TEST(AppMeasure, TheProbeReadsThePixelUnderThePointer) {
    // Revision 7's probe rows follow the colour settings: RUDRA's view, ACEScg, no checks.
    for (const char* k : {"viewer/ocioDisplay", "viewer/ocioView", "viewer/working"}) QSettings().remove(k);
    app::MainWindow w(false);
    w.resize(1600, 1000);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    synthetic_frame(w);
    w.measure_now();
    const FrameMeasure* m = w.measurement();
    for (const auto& at : std::vector<std::pair<double, double>>{{90.4, 10.9}, {2.0, 60.0}, {40.5, 30.5}}) {
        const auto probe = m->probe_at(at.first, at.second);
        ASSERT_TRUE(probe.has_value());
        w.probe_pixel(at, w.mapToGlobal(QPoint(500, 400)));
        const ProbePanelText t = probe_panel(probe);
        EXPECT_EQ(w.findChild<QLabel*>("probeXY")->text().toStdString(), t.xy);
        EXPECT_EQ(w.findChild<QLabel*>("probeNits")->text().toStdString(), t.nits);
        EXPECT_EQ(w.findChild<QLabel*>("probeNits")->property("state").toString(), "");
        EXPECT_TRUE(w.findChild<QLabel*>("probeNitsUnit")->isVisibleTo(&w));
        EXPECT_EQ(w.findChild<QLabel*>("probeDelta")->text().toStdString(), t.delta);
        EXPECT_EQ(w.findChild<QLabel*>("probeSrc")->text().toStdString(), t.src);
        EXPECT_EQ(w.findChild<QLabel*>("probeSrc")->property("state").toString().toStdString(), t.src_class);
        EXPECT_EQ(w.findChild<QLabel*>("probeBase")->text().toStdString(), t.base);
        EXPECT_EQ(w.findChild<QLabel*>("probeModel")->text().toStdString(), t.model);
        EXPECT_EQ(w.findChild<QLabel*>("probeModel")->property("state").toString().toStdString(), t.model_class);
        EXPECT_EQ(w.findChild<QLabel*>("probeMask")->text().toStdString(), t.mask);
        // The floating box: the page's rows, beside the pointer.
        ASSERT_TRUE(w.probe_box()->isVisible());
        const auto rows = probe_box(*probe);
        const auto labels = w.probe_box()->findChildren<QLabel*>();
        // The page's rows first, then view revision 6's native ones: the
        // original's codes, which are clamped, and the stops over the SDR white;
        // then revision 7's (17 Nov 2026): the pixel in the working space. With no
        // OCIO view and the checks off, no view code, gamut or invalid row.
        ASSERT_EQ(labels.size(), qsizetype(rows.size() * 2 + 8));
        EXPECT_EQ(labels[qsizetype(rows.size() * 2)]->text().toStdString(), "Original");
        EXPECT_EQ(labels[qsizetype(rows.size() * 2 + 2)]->text().toStdString(), "Clamped");
        EXPECT_EQ(labels[qsizetype(rows.size() * 2 + 4)]->text().toStdString(), "Over SDR white");
        EXPECT_EQ(labels[qsizetype(rows.size() * 2 + 6)]->text().toStdString(), "ACEScg");
        EXPECT_EQ(labels[qsizetype(rows.size() * 2 + 7)]->text().split(' ').size(), 3);   // R G B
        for (std::size_t r = 0; r < rows.size(); ++r) {
            EXPECT_EQ(labels[qsizetype(r * 2)]->text().toStdString(), rows[r].k);
            EXPECT_EQ(labels[qsizetype(r * 2 + 1)]->text().toStdString(), rows[r].v);
        }
    }
    // The clipped corner reads as clipped.
    w.probe_pixel(std::pair{95.0, 0.0}, w.mapToGlobal(QPoint(500, 400)));
    EXPECT_EQ(w.findChild<QLabel*>("probeSrc")->property("state").toString(), "clip");
    // Off the frame, or the probe put away: idle, no box.
    w.probe_pixel(std::nullopt);
    EXPECT_EQ(w.findChild<QLabel*>("probeNits")->property("state").toString(), "idle");
    EXPECT_EQ(w.findChild<QLabel*>("probeDelta")->text().toStdString(), "pick a pixel with Probe, or hold Alt");
    EXPECT_FALSE(w.probe_box()->isVisible());
}

// ---- step 9: the Deliver tab's master, as a background job ----------------

namespace {

MasterFrame small_frame() {
    MasterFrame f;
    f.sdr = SdrImage(PlanarBuffer(3, 12, 20, 0.6f));
    f.fields = Fields{PlanarBuffer(3, 12, 20, 0.1f), PlanarBuffer(1, 12, 20, 0.5f), PlanarBuffer(1, 12, 20, 0.0f)};
    return f;
}

std::filesystem::path fresh_dir(const std::string& name) {
    // The temporary folder by its real path: on macOS /var is /private/var, and
    // the app reports the paths it writes as they are.
    const auto root = std::filesystem::canonical(std::filesystem::temp_directory_path()) / ("rudra-app-master-" + name);
    std::filesystem::remove_all(root);
    return root;
}

QString status_of(app::MainWindow& w) { return w.findChild<QLabel*>("renderStatus")->text(); }

bool wait_for(const std::function<bool()>& done, int ms = 10000) {
    for (int i = 0; i < ms / 10 && !done(); ++i) QTest::qWait(10);
    return done();
}

}  // namespace

TEST(AppDeliver, MasterRendersThePlanAndSaysSo) {
    app::MainWindow w(false);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    auto prepare = [](std::size_t) -> Result<MasterFrame> { return small_frame(); };
    // No folder: the page's message, nothing rendered.
    w.master(prepare, 3);
    EXPECT_EQ(status_of(w), "Choose a render folder first.");
    EXPECT_FALSE(w.mastering());
    const auto root = fresh_dir("ok");
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(root.string()));
    w.findChild<QLineEdit*>("renderName")->setText("shot_010");
    w.findChild<QComboBox*>("renderMode")->setCurrentIndex(1);   // All loaded frames, sequence
    w.findChild<QSpinBox*>("renderStart")->setValue(1);
    w.master(prepare, 3);
    ASSERT_TRUE(wait_for([&] { return !w.mastering() && status_of(w).startsWith("Rendered"); }));
    // 1.2.6: and its QC report beside the masters, named on the status line
    EXPECT_EQ(status_of(w).toStdString(), "Rendered 3 frame(s) to " + root.string() + " \u00b7 QC: shot_010.qc.html");
    {
        QFile qc(QString::fromStdString((root / "shot_010.qc.html").string()));
        ASSERT_TRUE(qc.open(QIODevice::ReadOnly));
        const QString html = QString::fromUtf8(qc.readAll());
        EXPECT_TRUE(html.contains("QC report \u00b7 shot_010"));
        EXPECT_TRUE(html.contains("<b>Pass</b>") || html.contains("<b>Review</b>"));
        EXPECT_TRUE(html.contains("shot_010.000003"));   // every frame's row, from its sidecar
        EXPECT_TRUE(html.contains("Analytic reconstruction"));
    }
    EXPECT_EQ(w.findChild<QPushButton*>("btnMaster")->text(), "Master EXR");
    const QString log = w.log_panel()->plain_text();
    const auto first = root / "shot_010.000001.exr", last = root / "shot_010.000003.exr";
    EXPECT_TRUE(log.contains(QString::fromStdString("Render destination: " + first.string() + " \u2026 " + last.string())));
    for (int i = 1; i <= 3; ++i) {
        const auto exr = root / ("shot_010.00000" + std::to_string(i) + ".exr");
        EXPECT_TRUE(std::filesystem::exists(exr)) << exr;
        EXPECT_TRUE(log.contains(QString::fromStdString("Saved " + exr.string() + " \u00b7 20x12"))) << i;
    }
    // Again: refused, nothing replaced.
    w.master(prepare, 3);
    EXPECT_EQ(status_of(w).toStdString(), "Stopped after 0 / 3: Refusing to overwrite existing render: " + first.string());
    // A bad name and a relative folder, as the plan refuses them.
    w.findChild<QLineEdit*>("renderName")->setText("my shot");
    w.master(prepare, 3);
    EXPECT_EQ(status_of(w), "Stopped after 0 / 3: Render name must contain only letters, numbers, dots, underscores or hyphens");
    w.findChild<QLineEdit*>("renderName")->setText("shot");
    w.findChild<QLineEdit*>("renderDir")->setText("renders/out");
    w.findChild<QComboBox*>("renderMode")->setCurrentIndex(0);   // Current image
    w.master(prepare, 3);
    EXPECT_EQ(status_of(w), "Stopped after 0 / 1: Choose an absolute render folder on the Studio computer");
    std::filesystem::remove_all(root);
}

TEST(AppDeliver, TheOutputSizeWritesTheMastersAtItAndTheAiFillKeepsTheSources) {
    // 1.3 (23 Nov 2026): Output size on the Deliver tab; the analytic master is written at it.
    QSettings().setValue("deliver/size", "2x");
    {
        app::MainWindow w(false);
        w.show();
        ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
        auto* sz = w.findChild<QComboBox*>("deliverSize");
        ASSERT_NE(sz, nullptr);
        EXPECT_EQ(sz->count(), 4);
        EXPECT_EQ(sz->currentData().toString(), "2x");
        EXPECT_TRUE(sz->isEnabled());
        EXPECT_EQ(w.deliver_effective().size, "2x");
        const auto root = fresh_dir("output-size");
        w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(root.string()));
        w.findChild<QLineEdit*>("renderName")->setText("big");
        auto prepare = [](std::size_t) -> Result<MasterFrame> { return small_frame(); };
        w.master(prepare, 1);
        ASSERT_TRUE(wait_for([&] { return !w.mastering() && status_of(w).startsWith("Rendered"); }));
        const QString log = w.log_panel()->plain_text();
        EXPECT_TRUE(log.contains(QString::fromStdString("Saved " + (root / "big.exr").string() + " \u00b7 40x24"))) << log.toStdString();
        std::filesystem::remove_all(root);
        // The AI fill works at the source's size: the choice rests while it is on.
        w.set_deliver("source", "analytic");
        w.set_deliver("ai_generation", "1");
        w.set_deliver("ai_fill", "1");
        ASSERT_TRUE(w.deliver_effective().ai_fill);
        EXPECT_EQ(w.deliver_effective().size, "source");
        EXPECT_FALSE(sz->isEnabled());
        EXPECT_TRUE(sz->toolTip().contains("source size"));
        w.set_deliver("size", "hd");
        EXPECT_EQ(QSettings().value("deliver/size").toString(), "hd");
    }
    QSettings().clear();
}

TEST(AppDeliver, MasterEXRStopsARenderAfterTheFrameInHand) {
    app::MainWindow w(false);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    const auto root = fresh_dir("cancel");
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(root.string()));
    w.findChild<QComboBox*>("renderMode")->setCurrentIndex(1);
    std::atomic<int> started{0};
    w.master([&](std::size_t) -> Result<MasterFrame> {
        ++started;
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        return small_frame();
    }, 20);
    ASSERT_TRUE(w.mastering());
    ASSERT_TRUE(wait_for([&] { return started >= 1; }));
    w.findChild<QPushButton*>("btnMaster")->click();   // the button stops it
    ASSERT_TRUE(wait_for([&] { return !w.mastering() && status_of(w).startsWith("Stopped"); }));
    EXPECT_TRUE(status_of(w).contains(": cancelled")) << status_of(w).toStdString();   // then the QC of the frames written
    EXPECT_LT(started.load(), 20);
    EXPECT_EQ(w.findChild<QPushButton*>("btnMaster")->text(), "Master EXR");
    std::filesystem::remove_all(root);
}

// 1.3.2 (user request): the Render card shows this render's own progress, apart from the Batch queue: what is
// written and how far, then Done with the time and Open folder; its Stop keeps what was written.
TEST(AppDeliver, TheRenderCardShowsThisRendersProgress) {
    app::MainWindow w(false);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    auto* row = w.findChild<QWidget*>("renderProgressRow");
    auto* bar = w.findChild<QProgressBar*>("renderProgress");
    ASSERT_NE(row, nullptr);
    ASSERT_NE(bar, nullptr);
    EXPECT_TRUE(row->isHidden());
    const auto root = fresh_dir("render-progress");
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(root.string()));
    w.findChild<QComboBox*>("renderMode")->setCurrentIndex(1);
    w.master([&](std::size_t) -> Result<MasterFrame> {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        return small_frame();
    }, 3);
    EXPECT_FALSE(row->isHidden());
    EXPECT_TRUE(bar->format().contains("sequence")) << bar->format().toStdString();
    EXPECT_FALSE(w.findChild<QPushButton*>("renderStop")->isHidden());
    ASSERT_TRUE(wait_for([&] { return !w.mastering() && bar->format().startsWith("Done: 3 frames in"); }))
        << bar->format().toStdString();
    EXPECT_EQ(bar->value(), bar->maximum());
    EXPECT_TRUE(w.findChild<QPushButton*>("renderStop")->isHidden());
    EXPECT_FALSE(w.findChild<QPushButton*>("renderOpenFolder")->isHidden());

    // A longer one, stopped from the bar.
    const auto root2 = fresh_dir("render-progress-stop");
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(root2.string()));
    std::atomic<int> started{0};
    w.master([&](std::size_t) -> Result<MasterFrame> {
        ++started;
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        return small_frame();
    }, 20);
    ASSERT_TRUE(wait_for([&] { return started >= 1; }));
    w.findChild<QPushButton*>("renderStop")->click();
    ASSERT_TRUE(wait_for([&] { return !w.mastering() && bar->format().startsWith("Stopped after"); }))
        << bar->format().toStdString();
    EXPECT_LT(started.load(), 20);
    w.stop_render();   // nothing running: it starts nothing
    EXPECT_FALSE(w.mastering());
    std::filesystem::remove_all(root);
    std::filesystem::remove_all(root2);
}

// ---- step 5: the scope widgets against the page's own rasters -------------

namespace {

const json& scope_golden() {
    static const json g = [] {
        std::ifstream f(std::string(RUDRA_GOLDEN_DIR) + "/scopes/drawings.json");
        return json::parse(f);
    }();
    return g;
}

// How far two rasters of the same drawing are apart: the mean difference in
// codes, and the share of pixels whose channels all lie within `tol`.
struct Agreement {
    double mean = 1e9, within = 0.0;
    int worst = 0;
};
Agreement agreement(const QImage& a, const QImage& b, int tol) {
    Agreement r;
    const QImage x = a.convertToFormat(QImage::Format_RGB32), y = b.convertToFormat(QImage::Format_RGB32);
    if (x.size() != y.size()) return r;
    double sum = 0.0;
    long good = 0, all = 0;
    for (int row = 0; row < x.height(); ++row)
        for (int col = 0; col < x.width(); ++col) {
            const QRgb p = x.pixel(col, row), q = y.pixel(col, row);
            const int dr = std::abs(qRed(p) - qRed(q)), dg = std::abs(qGreen(p) - qGreen(q)),
                      db = std::abs(qBlue(p) - qBlue(q));
            sum += (dr + dg + db) / 3.0;
            const int d = std::max({dr, dg, db});
            r.worst = std::max(r.worst, d);
            good += d <= tol;
            ++all;
        }
    r.mean = sum / double(all);
    r.within = double(good) / double(all);
    return r;
}

// The pixels a drawing's labels change: where `with` and `without` differ.
std::vector<bool> changed(const QImage& with, const QImage& without) {
    const QImage x = with.convertToFormat(QImage::Format_RGB32), y = without.convertToFormat(QImage::Format_RGB32);
    std::vector<bool> m(std::size_t(x.width()) * std::size_t(x.height()), false);
    for (int row = 0; row < x.height(); ++row)
        for (int col = 0; col < x.width(); ++col) {
            const QRgb p = x.pixel(col, row), q = y.pixel(col, row);
            m[std::size_t(row) * std::size_t(x.width()) + std::size_t(col)] =
                std::max({std::abs(qRed(p) - qRed(q)), std::abs(qGreen(p) - qGreen(q)),
                          std::abs(qBlue(p) - qBlue(q))}) > 16;
        }
    return m;
}

// The share of `a`'s pixels with a pixel of `b` within one pixel of them.
double covered(const std::vector<bool>& a, const std::vector<bool>& b, int w, int h) {
    long n = 0, hit = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (!a[std::size_t(y) * std::size_t(w) + std::size_t(x)]) continue;
            ++n;
            bool near = false;
            for (int dy = -1; dy <= 1 && !near; ++dy)
                for (int dx = -1; dx <= 1 && !near; ++dx) {
                    const int u = x + dx, v = y + dy;
                    near = u >= 0 && v >= 0 && u < w && v < h && b[std::size_t(v) * std::size_t(w) + std::size_t(u)];
                }
            hit += near;
        }
    return n ? double(hit) / double(n) : 1.0;
}

// Where each <text> of a drawing lands in a widget of `target`: the
// transform paint_svg uses (viewBox, xMidYMid meet), a monospaced width.
struct LabelBox {
    std::string text;
    QRectF box;
    bool middle = false;
};
std::vector<LabelBox> label_boxes(const SvgDrawing& d, const QRectF& target) {
    std::vector<LabelBox> out;
    double vx = 0, vy = 0, vw = 1, vh = 1;
    std::sscanf(d.view_box.c_str(), "%lf %lf %lf %lf", &vx, &vy, &vw, &vh);
    const double k = std::min(target.width() / vw, target.height() / vh);
    const double ox = target.x() + (target.width() - vw * k) / 2.0 - vx * k;
    const double oy = target.y() + (target.height() - vh * k) / 2.0 - vy * k;
    std::function<void(const SvgElement&)> walk = [&](const SvgElement& e) {
        for (const auto& c : e.children) walk(c);
        if (e.tag != "text") return;
        const double size = std::stod(*e.attr("font-size")) * k;
        const double wd = 0.6 * size * double(e.text.size());
        double x = ox + std::stod(*e.attr("x")) * k;
        const double y = oy + std::stod(*e.attr("y")) * k;
        const std::string* a = e.attr("text-anchor");
        const bool middle = a && *a == "middle";
        if (middle) x -= wd / 2.0;
        out.push_back({e.text, QRectF(x - 2, y - size - 2, wd + 4, size * 1.3 + 4), middle});
    };
    for (const auto& e : d.elements) walk(e);
    return out;
}

// A mask inside a box: its left and right extent, its vertical centre of
// mass, and how many pixels it has there.
struct Extent {
    double left = 0, right = 0, cy = 0;
    int n = 0;
};
Extent extent(const std::vector<bool>& m, int w, int h, const QRectF& box) {
    Extent e;
    double sy = 0;
    e.left = 1e9;
    e.right = -1e9;
    for (int y = std::max(0, int(box.top())); y < std::min(h, int(std::ceil(box.bottom()))); ++y)
        for (int x = std::max(0, int(box.left())); x < std::min(w, int(std::ceil(box.right()))); ++x)
            if (m[std::size_t(y) * std::size_t(w) + std::size_t(x)]) {
                e.left = std::min(e.left, double(x));
                e.right = std::max(e.right, double(x));
                sy += y;
                ++e.n;
            }
    if (e.n) e.cy = sy / e.n;
    return e;
}

QImage grab_at(QWidget& w, int width, int height) {
    w.setFixedSize(width, height);
    w.setAttribute(Qt::WA_DontShowOnScreen, true);
    w.show();
    QApplication::processEvents();
    return w.grab().toImage();
}

}  // namespace

TEST(AppScopes, WaveformAndHistogramLookAsThePageDrawsThem) {
    for (const auto& c : scope_golden()["cases"]) {
        const std::string name = c["name"];
        ScopeData s;
        for (const char* k : {"lo", "q1", "mid", "q3", "hi"})
            (k == std::string("lo") ? s.lo : k == std::string("q1") ? s.q1 : k == std::string("mid") ? s.mid
             : k == std::string("q3") ? s.q3 : s.hi) = c["scopes"][k].get<std::vector<double>>();
        s.histogram = c["scopes"]["histogram"].get<std::vector<double>>();
        std::optional<double> maxcll;
        if (!c["metrics"].is_null()) {
            maxcll = c["metrics"]["maxcll"].is_null() ? std::nan("") : c["metrics"]["maxcll"].get<double>();
        }
        for (const char* part : {"wave", "hist"}) {
            const auto& box = c["drawn"][part]["box"];
            app::ScopePlot plot(part, part == std::string("wave") ? app::ScopePlot::Kind::Waveform
                                                                  : app::ScopePlot::Kind::Histogram,
                                box[1].get<int>());
            plot.set_data(s, maxcll);
            plot.set_text_shown(false);
            const QImage got = grab_at(plot, box[0].get<int>(), box[1].get<int>());
            const std::string base = std::string(RUDRA_GOLDEN_DIR) + "/scopes/" + name + "_" + part;
            const QImage want(QString::fromStdString(base + "_notext.png"));
            ASSERT_FALSE(want.isNull()) << name << " " << part;
            // The geometry and colour, labels hidden: equal but for how two
            // rasterisers cover an edge (a missing or misplaced band, bar or
            // line moves the mean past a code and the share under 97 %).
            const Agreement a = agreement(got, want, 8);
            if (a.mean > 1.0 || a.within < 0.97) got.save(QString::fromStdString("/tmp/native_scope_" + name + "_" + part + ".png"));
            EXPECT_LE(a.mean, 1.0) << name << " " << part;
            EXPECT_GE(a.within, 0.97) << name << " " << part << ": " << a.within * 100 << " % within 8 codes";
            // The labels: drawn where the page draws them. Glyphs differ
            // between rasterisers, so this compares where, not how.
            plot.set_text_shown(true);
            const QImage got_text = plot.grab().toImage();
            const QImage want_text(QString::fromStdString(base + ".png"));
            const int w = got.width(), h = got.height();
            const auto ours = changed(got_text, got), page = changed(want_text, want);
            EXPECT_GE(covered(ours, page, w, h), 0.8) << name << " " << part << ": our labels where the page has none";
            EXPECT_GE(covered(page, ours, w, h), 0.8) << name << " " << part << ": the page's labels missing";
            // And each label in its place: around every <text> of the display
            // list, the page's glyphs and ours start (or, centred, centre)
            // within a pixel and sit on the same line. How long a string runs
            // is the platform's (Chromium on Linux rounds each advance to a
            // whole pixel at these sizes, on Windows and macOS it does not),
            // so the far end is not compared.
            for (const auto& l : label_boxes(plot.drawing(), QRectF(1, 1, w - 2, h - 2))) {
                const Extent pe = extent(page, w, h, l.box), oe = extent(ours, w, h, l.box);
                ASSERT_GT(pe.n, 0) << name << " " << part << ": the page drew no \"" << l.text << "\"";
                ASSERT_GT(oe.n, 0) << name << " " << part << ": no \"" << l.text << "\"";
                const double px = l.middle ? (pe.left + pe.right) / 2.0 : pe.left;
                const double ox = l.middle ? (oe.left + oe.right) / 2.0 : oe.left;
                EXPECT_LE(std::abs(px - ox), 1.0) << name << " " << part << " \"" << l.text << "\" x";
                EXPECT_LE(std::abs(pe.cy - oe.cy), 1.0) << name << " " << part << " \"" << l.text << "\" y";
            }        }
    }
}

TEST(AppScopes, VectorscopeLooksAsThePageDrawsIt) {
    const auto& v = scope_golden()["vector"];
    const int w = v["sample"]["width"], h = v["sample"]["height"];
    const auto rgba = v["sample"]["rgba"].get<std::vector<double>>();
    PlanarBuffer sample(3, h, w);
    for (int i = 0; i < w * h; ++i)
        for (int ch = 0; ch < 3; ++ch) sample.plane(ch)[i] = float(rgba[std::size_t(i) * 4 + std::size_t(ch)]);
    app::VectorscopeView view;
    view.set_image(vectorscope(sample));
    const QImage got = grab_at(view, v["plot_box"][0].get<int>(), v["plot_box"][1].get<int>());
    const QImage want(QString::fromStdString(std::string(RUDRA_GOLDEN_DIR) + "/scopes/vector.png"));
    ASSERT_FALSE(want.isNull());
    // The picture itself is Phase 2's, equal to the page's canvas; what is
    // compared here is its placing, scaling and frame (labels included).
    const Agreement a = agreement(got, want, 8);
    if (a.mean > 1.0 || a.within < 0.985) got.save("/tmp/native_scope_vector.png");
    EXPECT_LE(a.mean, 1.0);
    EXPECT_GE(a.within, 0.985) << a.within * 100 << " % within 8 codes (worst " << a.worst << ")";
}


// ---------------------------------------------------------------------------
// Phase 3 step 10: the checkpoint manager and the first run
// ---------------------------------------------------------------------------

namespace {

// A backend that answers at once with fields of its own level, so a frame
// says which model made it.
class FakeBackend : public InferenceBackend {
public:
    FakeBackend(float level, std::shared_ptr<std::atomic<int>> calls, std::shared_ptr<std::atomic<bool>> pump = {})
        : level_(level), calls_(std::move(calls)), pump_(std::move(pump)) {}
    BackendInfo info() const override { return {Runtime::OnnxRuntime, Device::Cpu, "fake", "CPUExecutionProvider"}; }
    // Pumping: the shadow weight jumps with a marker in the frame's corner (1
    // where it is bright, 0.25 where it is dark), as a gate can on grain.
    Result<FrameScalars> frame_pass(const SdrImage& s) override {
        FrameScalars f;
        if (pump_ && pump_->load()) f.shadow_weight = s.buffer().plane(0)[0] > 0.5f ? 1.0f : 0.25f;
        return f;
    }
    Result<Fields> tile_pass(const SdrImage& tile, const FrameScalars&) override {
        ++*calls_;
        const int h = tile.height(), w = tile.width();
        return Fields{PlanarBuffer(3, h, w, level_), PlanarBuffer(1, h, w, 0.5f), PlanarBuffer(1, h, w, 0.0f)};
    }

private:
    float level_;
    std::shared_ptr<std::atomic<int>> calls_;
    std::shared_ptr<std::atomic<bool>> pump_;
};

void write_manifest(const std::filesystem::path& dir, const std::string& name) {
    std::filesystem::create_directories(dir);
    const json tol{{"atol", 1e-5}, {"rtol", 1e-5}};
    const std::string z(64, '0');
    const json m{{"contract", "1.0"}, {"name", name}, {"source", {{"file", name + ".pt"}, {"sha256", z}}},
                 {"exported", "2026-09-24T00:00:00Z"},
                 {"network", {{"base_channels", 32}, {"corpus_ev", -1.0}, {"log_scale", 16.0}, {"max_hdr", 4.0},
                              {"heads", {{"residual_gate", false}, {"shadow_gate", true}, {"curve", false}}},
                              {"curve_params", 1}}},
                 {"tiling", {{"tile_size", 512}, {"overlap", 64}}},
                 {"files", {{"torchscript", "model.ts"}, {"onnx_frame", "f.onnx"}, {"onnx_tile", "t.onnx"},
                            {"golden", "golden/golden.json"}, {"torchscript_sha256", z}, {"onnx_frame_sha256", z},
                            {"onnx_tile_sha256", name + z.substr(name.size())}}},
                 {"onnx_inputs", {{"frame", {"sdr"}}, {"tile", {"sdr"}}}},
                 {"tolerance", {{"torchscript", tol}, {"onnx", tol}}}};
    std::ofstream(dir / "manifest.json") << m.dump(1);
}

struct Models {
    std::filesystem::path root;
    std::map<std::string, std::shared_ptr<std::atomic<int>>> calls;   // tile passes, by package name
    std::map<std::string, int> tests;                                 // self-tests run, by package name
    std::set<std::string> drifting;                                   // these fail their self-test
    std::shared_ptr<std::atomic<bool>> pump = std::make_shared<std::atomic<bool>>(false);   // FakeBackend
};

// Three packages (alpha, beta, gamma) in a models.json root; the window opens
// them through fakes and runs a fake self-test.
std::shared_ptr<Models> fake_models(app::MainWindow& w, const std::string& tag) {
    auto m = std::make_shared<Models>();
    m->root = fresh_dir("models-" + tag);
    const std::map<std::string, float> levels{{"alpha", 0.1f}, {"beta", 0.2f}, {"gamma", 0.3f}};
    for (const auto& [name, level] : levels) {
        write_manifest(m->root / name, name);
        m->calls[name] = std::make_shared<std::atomic<int>>(0);
    }
    std::ofstream(m->root / "models.json") << json{{"default", "beta.pt"},
                                                   {"models", {{{"file", "alpha.pt"}, {"kind", "sdr2hdr"}, {"title", "Alpha"}},
                                                               {{"file", "beta.pt"}, {"kind", "sdr2hdr"}, {"title", "Beta"}},
                                                               {{"file", "gamma.pt"}, {"kind", "sdr2hdr"}, {"title", "Gamma"}}}}}
                                                  .dump();
    app::MainWindow::ModelHooks h;
    h.verify_files = false;
    h.open = [m, levels](const ModelManifest& man, std::optional<BackendChoice> c) -> Result<OpenedBackend> {
        return OpenedBackend{std::make_unique<FakeBackend>(levels.at(man.name), m->calls.at(man.name), m->pump),
                             c.value_or(BackendChoice{Runtime::OnnxRuntime, Device::Cpu})};
    };
    h.test = [m](const ModelManifest& man, InferenceBackend& b) -> Result<SelfTestReport> {
        SelfTestReport r;
        r.backend = b.info();
        r.frames = 16;
        r.stitched = true;
        r.outputs["residual"].max_abs = m->drifting.count(man.name) ? 0.5 : 1e-6;
        r.outputs["residual"].excess = m->drifting.count(man.name) ? 0.4 : -1.0;
        ++m->tests[man.name];
        return r;
    };
    w.set_model_hooks(h);
    w.set_model_roots({m->root});
    return m;
}

bool use(app::MainWindow& w, const std::filesystem::path& p, QString* why = nullptr,
         std::optional<BackendChoice> c = std::nullopt) {
    std::optional<bool> result;
    w.use_model(p, c, [&](bool ok, const QString& y) {
        result = ok;
        if (why) *why = y;
    });
    EXPECT_TRUE(wait_for([&] { return result.has_value(); }));
    return result.value_or(false);
}

QString text_of(QWidget& w, const char* id) {
    auto* l = w.findChild<QLabel*>(id);
    return l ? l->text() : QString("<no %1>").arg(id);
}

}  // namespace

TEST(AppModels, TheCatalogPicksTheRegistrysDefaultAndThePillsSayIt) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "pick");
    ASSERT_EQ(w.catalog().entries.size(), 3u);
    ASSERT_TRUE(w.catalog().chosen);
    EXPECT_EQ(w.catalog().entries[*w.catalog().chosen].package.filename(), "beta");
    EXPECT_EQ(text_of(w, "ckpt"), "no model");
    ASSERT_TRUE(use(w, m->root / "beta"));
    EXPECT_EQ(text_of(w, "ckpt"), "beta");
    EXPECT_EQ(text_of(w, "device"), "CPU");   // the page's info.gpu for a CPU run
    EXPECT_EQ(w.findChild<QLabel*>("lamp")->property("state").toString(), "on");
    const QString log = w.log_panel()->plain_text();
    EXPECT_TRUE(log.contains("self-test passed, 16 golden frames + stitch")) << log.toStdString();
    EXPECT_TRUE(log.contains("device CPU"));
    EXPECT_TRUE(log.contains("drop frames — the network runs once each, then the grade is local"));
    EXPECT_EQ(QSettings().value("model/package").toString().toStdString(), (m->root / "beta").string());
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(AppDeliver, AFirstRunWithoutAModelCanMaster) {
    // 18 Nov 2026: with no model installed, Master EXR stayed greyed out with no reason given.
    QSettings().clear();
    app::MainWindow w(true);   // as the app opens: the viewer's frame path too
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    w.open_source(QString::fromStdString((std::filesystem::path(RUDRA_GOLDEN_DIR) / "decode").string()));
    ASSERT_GE(w.frame_count(), 1u);
    auto* master = w.findChild<QPushButton*>("btnMaster");
    ASSERT_NE(master, nullptr);
    ASSERT_TRUE(wait_for([&] { return master->isEnabled(); }));
    const auto root = fresh_dir("first_run");
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(root.string()));
    w.findChild<QLineEdit*>("renderName")->setText("first");
    master->click();
    ASSERT_TRUE(wait_for([&] { return !w.mastering(); }, 30000));
    bool wrote = false;
    for (const auto& e : std::filesystem::directory_iterator(root))
        wrote = wrote || e.path().extension() == ".exr";
    EXPECT_TRUE(wrote) << status_of(w).toStdString();
}

TEST(AppModels, SwitchingModelsMidSessionKeepsTheSession) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "switch");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.set_use_model(true);   // the model's fields, not the analytic reconstruction's
    w.open_source(QString::fromStdString((std::filesystem::path(RUDRA_GOLDEN_DIR) / "decode").string()));
    ASSERT_GE(w.frame_count(), 10u);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    w.run("next");
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.current_index() == 2 && w.frame_fields() &&
                                      w.frame_fields()->residual.at(0, 0, 0) == 0.1f && *m->calls["alpha"] >= 3; }));
    // A grade with undo behind it.
    w.run("strength-up");
    w.run("mode-shadows");
    w.run("preserve");
    const std::string params = w.session().params_json();
    const auto undo = w.session().undo_depth();
    ASSERT_GE(undo, 3u);

    ASSERT_TRUE(use(w, m->root / "gamma"));
    EXPECT_EQ(text_of(w, "ckpt"), "gamma");
    // The same frames, the same frame, the same grade and undo; the new
    // model's fields for that frame.
    EXPECT_GE(w.frame_count(), 10u);
    EXPECT_EQ(w.current_index(), 2);
    EXPECT_EQ(w.session().params_json(), params);
    EXPECT_EQ(w.session().undo_depth(), undo);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() && w.frame_fields()->residual.at(0, 0, 0) == 0.3f; }));
    EXPECT_GE(*m->calls["gamma"], 1);
    // And back: alpha's fields again, from alpha, not a cache of gamma's.
    ASSERT_TRUE(use(w, m->root / "alpha"));
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() && w.frame_fields()->residual.at(0, 0, 0) == 0.1f; }));
    EXPECT_EQ(w.session().params_json(), params);
}
#endif

TEST(AppModels, AModelThatDriftsIsRefusedAndTheOneInUseStays) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "drift");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    m->drifting.insert("gamma");
    QString why;
    EXPECT_FALSE(use(w, m->root / "gamma", &why));
    EXPECT_TRUE(why.startsWith("model gamma refused on ONNX Runtime on CPU: self-test FAILED (residual)")) << why.toStdString();
    EXPECT_EQ(text_of(w, "ckpt"), "alpha");
    EXPECT_EQ(w.model_package(), m->root / "alpha");
    // A folder that is not a package says so and changes nothing.
    EXPECT_FALSE(use(w, m->root, &why));
    EXPECT_TRUE(why.startsWith("This folder is not a RUDRA model package.")) << why.toStdString();
    EXPECT_EQ(text_of(w, "ckpt"), "alpha");
}

TEST(AppModels, TheGoldensRunOncePerPackageAndBackend) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "once");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    ASSERT_TRUE(use(w, m->root / "beta"));
    ASSERT_TRUE(use(w, m->root / "alpha"));
    EXPECT_EQ(m->tests["alpha"], 1);
    EXPECT_EQ(m->tests["beta"], 1);
    // Another backend is another check.
    ASSERT_TRUE(use(w, m->root / "alpha", nullptr, BackendChoice{Runtime::LibTorch, Device::Cpu}));
    EXPECT_EQ(m->tests["alpha"], 2);
    EXPECT_EQ(w.model_backend(), (std::optional<BackendChoice>{BackendChoice{Runtime::LibTorch, Device::Cpu}}));
}

TEST(AppModels, ABareStartOpensTheLastPackageOnItsBackend) {
    QSettings().clear();
    QSettings().setValue("firstRun/done", true);
    {
        app::MainWindow w(false);
        auto m = fake_models(w, "boot");
        w.boot();   // nothing remembered: the registry's default
        ASSERT_TRUE(wait_for([&] { return !w.loading_model() && !w.model_package().empty(); }));
        EXPECT_EQ(w.model_package(), m->root / "beta");
        ASSERT_TRUE(use(w, m->root / "gamma", nullptr, BackendChoice{Runtime::LibTorch, Device::Cpu}));
    }
    app::MainWindow w(false);
    auto m = fake_models(w, "boot2");
    // The remembered one is from the first window's folder (still there).
    w.boot();
    ASSERT_TRUE(wait_for([&] { return !w.loading_model() && !w.model_package().empty(); }));
    EXPECT_EQ(w.model_package().filename(), "gamma");
    EXPECT_EQ(w.model_backend()->key(), "libtorch/cpu");
    EXPECT_EQ(w.findChild<QDialog*>("firstRun"), nullptr);
}

namespace {
// Point the fake registry's default at another package, as a release that
// replaces its default model does (shadow_v1 -> v8, 9 Oct 2026).
void set_default(const Models& m, const std::string& file) {
    std::ofstream(m.root / "models.json") << json{{"default", file},
                                                  {"models", {{{"file", "alpha.pt"}, {"kind", "sdr2hdr"}, {"title", "Alpha"}},
                                                              {{"file", "beta.pt"}, {"kind", "sdr2hdr"}, {"title", "Beta"}},
                                                              {{"file", "gamma.pt"}, {"kind", "sdr2hdr"}, {"title", "Gamma"}}}}}
                                                 .dump();
}
QString log_text(app::MainWindow& w) { return w.log_panel()->plain_text(); }
bool booted(app::MainWindow& w) {
    w.boot();
    return wait_for([&] { return !w.loading_model() && !w.model_package().empty(); });
}
}  // namespace

TEST(AppModels, ABareStartFollowsTheDefaultWhenItMoves) {
    QSettings().clear();
    QSettings().setValue("firstRun/done", true);
    app::MainWindow w(false);
    auto m = fake_models(w, "follow");
    ASSERT_TRUE(booted(w));
    EXPECT_EQ(w.model_package(), m->root / "beta");   // the default, never picked
    set_default(*m, "alpha.pt");
    ASSERT_TRUE(booted(w));
    EXPECT_EQ(w.model_package(), m->root / "alpha");
    EXPECT_TRUE(log_text(w).contains("the default model is now Alpha; opening it instead of beta")) << log_text(w).toStdString();
}

TEST(AppModels, APickedPackageStaysPickedWhenTheDefaultMoves) {
    QSettings().clear();
    QSettings().setValue("firstRun/done", true);
    app::MainWindow w(false);
    auto m = fake_models(w, "picked");
    ASSERT_TRUE(booted(w));
    ASSERT_TRUE(use(w, m->root / "gamma"));
    set_default(*m, "alpha.pt");
    ASSERT_TRUE(booted(w));
    EXPECT_EQ(w.model_package(), m->root / "gamma");
    EXPECT_FALSE(log_text(w).contains("the default model is now"));
}

TEST(AppModels, OldSettingsGiveWayToTheDefaultOnlyForAPackageOutsideTheCatalog) {
    // Settings written before model/followsDefault existed: an older beta's
    // own package (outside every folder this install searches) gives way...
    QSettings().clear();
    QSettings().setValue("firstRun/done", true);
    app::MainWindow w(false);
    auto old = fake_models(w, "old-install");
    auto m = fake_models(w, "new-install");   // the roots are now only this one
    QSettings().setValue("model/package", QString::fromStdString((old->root / "alpha").string()));
    ASSERT_TRUE(booted(w));
    EXPECT_EQ(w.model_package(), m->root / "beta");
    EXPECT_TRUE(log_text(w).contains("the default model is now Beta")) << log_text(w).toStdString();
    // ...while one inside them is taken as picked.
    QSettings().clear();
    QSettings().setValue("firstRun/done", true);
    QSettings().setValue("model/package", QString::fromStdString((m->root / "gamma").string()));
    ASSERT_TRUE(booted(w));
    EXPECT_EQ(w.model_package(), m->root / "gamma");
}

// Startup (9 Oct 2026): a packaged RUDRA ignores Qt settings other software
// left in the environment, and keeps a log file.
namespace {
struct SavedEnv {
    std::vector<std::pair<const char*, std::optional<QByteArray>>> saved;
    explicit SavedEnv(std::initializer_list<const char*> names) {
        for (const char* n : names)
            saved.emplace_back(n, qEnvironmentVariableIsSet(n) ? std::optional<QByteArray>(qgetenv(n)) : std::nullopt);
    }
    ~SavedEnv() {
        for (const auto& [n, v] : saved) {
            if (v) qputenv(n, *v);
            else qunsetenv(n);
        }
    }
};
}  // namespace

TEST(AppStartup, ForeignQtSettingsGiveWayToTheShippedPlugins) {
    SavedEnv keep{"QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QT_QPA_PLATFORM"};
    const auto exe = std::filesystem::temp_directory_path() / "rudra-app-startup-exe";
    std::filesystem::remove_all(exe);
    // A development build on the system's Qt ships no plugins: nothing changes.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    EXPECT_TRUE(app::shipped_platforms_dir(exe).empty());
    EXPECT_TRUE(app::ignore_foreign_qt_environment({}).empty());
    EXPECT_EQ(qgetenv("QT_QPA_PLATFORM"), "offscreen");
    // A package: the plugins beside the exe (Windows), or in the bundle (macOS).
    std::filesystem::create_directories(exe / "platforms");
    std::ofstream(exe / "platforms" / "qwindows.dll") << "";
    const auto dir = app::shipped_platforms_dir(exe);
    ASSERT_EQ(dir, exe / "platforms");
    qputenv("QT_PLUGIN_PATH", "C:/conda/Library/plugins");
    qputenv("QT_QPA_PLATFORM_PLUGIN_PATH", "C:/conda/Library/plugins/platforms");
    qputenv("QT_QPA_PLATFORM", "offscreen");   // the package has no offscreen plugin
    const auto ignored = app::ignore_foreign_qt_environment(dir);
    ASSERT_EQ(ignored.size(), 3u);
    EXPECT_NE(ignored[0].find("QT_PLUGIN_PATH=C:/conda/Library/plugins"), std::string::npos) << ignored[0];
    EXPECT_NE(ignored[2].find("no 'offscreen' platform plugin"), std::string::npos) << ignored[2];
    EXPECT_FALSE(qEnvironmentVariableIsSet("QT_PLUGIN_PATH"));
    EXPECT_FALSE(qEnvironmentVariableIsSet("QT_QPA_PLATFORM_PLUGIN_PATH"));
    EXPECT_FALSE(qEnvironmentVariableIsSet("QT_QPA_PLATFORM"));
    // A plugin the package does ship stays chosen, options and all.
    qputenv("QT_QPA_PLATFORM", "windows:darkmode=2");
    EXPECT_TRUE(app::ignore_foreign_qt_environment(dir).empty());
    EXPECT_EQ(qgetenv("QT_QPA_PLATFORM"), "windows:darkmode=2");
    // macOS: RUDRA.app/Contents/MacOS/RUDRA beside Contents/PlugIns/platforms.
    const auto bundle = exe / "RUDRA.app" / "Contents";
    std::filesystem::create_directories(bundle / "MacOS");
    std::filesystem::create_directories(bundle / "PlugIns" / "platforms");
    EXPECT_EQ(app::shipped_platforms_dir(bundle / "MacOS"), bundle / "PlugIns" / "platforms");
    std::filesystem::remove_all(exe);
}

TEST(AppStartup, TheLogFileRotatesAndKeepsTheWindowsLog) {
    const auto dir = std::filesystem::temp_directory_path() / "rudra-app-startup-log";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "rudra.log") << std::string(64, 'x');   // past the limit below
    std::ofstream(dir / "rudra.1.log") << "older";
    const QString path = app::install_app_log(QString::fromStdString(dir.string()), 32, 2);
    ASSERT_FALSE(path.isEmpty());
    EXPECT_EQ(app::app_log_path(), path);
    EXPECT_TRUE(std::filesystem::exists(dir / "rudra.1.log"));   // the big one, moved
    EXPECT_TRUE(std::filesystem::exists(dir / "rudra.2.log"));   // the older one, moved on
    app::MainWindow w(false);
    w.log("a line in the window");
    qWarning("a Qt warning");
    QFile f(path);
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    EXPECT_TRUE(text.contains("app   a line in the window")) << text.toStdString();
    EXPECT_TRUE(text.contains("warn  a Qt warning")) << text.toStdString();
}

TEST(AppModels, NoPackageAnywhereSaysWhereItLooked) {
    QSettings().clear();
    QSettings().setValue("firstRun/done", true);
    app::MainWindow w(false);
    w.set_model_roots({fresh_dir("empty-a"), fresh_dir("empty-b")});
    w.boot();
    EXPECT_EQ(text_of(w, "ckpt"), "no model package found");
    EXPECT_TRUE(w.log_panel()->plain_text().contains(
        "no reconstruction model package in 2 folder(s)"));
}

TEST(AppModels, TheManagerListsSwitchesAndAddsFolders) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "manager");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.run("models");
    auto* dlg = find<app::ModelManager>(w, "modelManager");
    ASSERT_NE(dlg, nullptr);
    auto* list = dlg->list();
    ASSERT_EQ(list->topLevelItemCount(), 3);
    EXPECT_EQ(list->topLevelItem(0)->text(0), "Alpha");
    EXPECT_EQ(list->topLevelItem(0)->text(3), "in use");
    EXPECT_EQ(list->topLevelItem(1)->text(3), "opens on a bare start");
    EXPECT_EQ(list->currentItem(), list->topLevelItem(0));
    dlg->select(2);
    EXPECT_EQ(list->currentItem(), list->topLevelItem(2));
    dlg->use_selected();
    ASSERT_TRUE(wait_for([&] { return !w.loading_model() && w.model_package().filename() == "gamma"; }));
    EXPECT_EQ(list->topLevelItem(2)->text(3), "in use");
    EXPECT_TRUE(dlg->findChild<QLabel*>("ckptStatus")->text().startsWith("In use: gamma on ONNX Runtime on CPU"));
    // A second folder joins the list.
    const auto more = fresh_dir("models-more");
    write_manifest(more / "delta", "delta");
    w.add_model_root(more);
    dlg->refresh();
    EXPECT_EQ(list->topLevelItemCount(), 4);
    EXPECT_EQ(list->topLevelItem(3)->text(0), "delta");
    // The backend list is every choice this build has, after Automatic.
    auto* combo = dlg->findChild<QComboBox*>("ckptBackend");
    EXPECT_EQ(combo->count(), int(backend_choices().size()) + 1);
}

TEST(AppModels, TheFirstRunReportsTheDisplaysRealPeak) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "first");
    w.boot();   // first start: the check, nothing loaded behind it
    auto* fr = find<app::FirstRun>(w, "firstRun");
    ASSERT_NE(fr, nullptr);
    EXPECT_TRUE(fr->isVisible());
    EXPECT_TRUE(w.model_package().empty());
    EXPECT_EQ(fr->findChild<QLabel*>("frDisplay")->text(), "Display not checked");   // no viewer in the tests
    // What the card's viewer reports on the PA279CRV through DXGI.
    fr->set_display(DisplayTarget::scrgb(418.0), "scRGB", "DXGI");
    EXPECT_EQ(fr->findChild<QLabel*>("frDisplay")->text(), "HDR display, 418 nits");
    EXPECT_TRUE(fr->findChild<QLabel*>("frDisplayDetail")->text().contains("the 600, 1,000 and 2,000 nit patches clip"));
    fr->set_display(DisplayTarget::sdr(), "SDR", "swapchain");
    EXPECT_EQ(fr->findChild<QLabel*>("frDisplay")->text(), "SDR display");
    EXPECT_TRUE(fr->findChild<QLabel*>("frModel")->text().startsWith("Beta"));
    // The GPU step says what it found before any model loads (9 Nov 2026 feedback).
    EXPECT_FALSE(fr->findChild<QLabel*>("frGpu")->text().isEmpty());
    EXPECT_FALSE(fr->findChild<QLabel*>("frGpuDetail")->text().isEmpty());
    fr->test_model();
    ASSERT_TRUE(wait_for([&] { return !w.loading_model() && !w.model_package().empty(); }));
    EXPECT_EQ(fr->findChild<QLabel*>("frModelStatus")->text(), "Ready: beta on ONNX Runtime on CPU");
    fr->start();
    EXPECT_TRUE(QSettings().value("firstRun/done").toBool());
    EXPECT_FALSE(fr->isVisible());
}

// 16 Nov 2026 (1.2.5, the RTX 5070 tester): a Beta 2 package left by an older version (1.0.0 to 1.0.2
// put sdr2hdr_image_v8 beside the app) and the settings that used it. It is never opened by itself:
// not picked, not the "last package", not loaded by a start; Check this computer moves it aside.
TEST(AppModels, ARetiredBeta2ModelIsNeverOpenedByItself) {
    QSettings().clear();
    QSettings().setValue("firstRun/done", true);
    app::MainWindow w(false);
    auto m = fake_models(w, "beta2");
    const auto old_root = fresh_dir("beta2-old-install");
    write_manifest(old_root / "sdr2hdr_image_v8", "sdr2hdr_image_v8");
    w.add_model_root(old_root);
    QSettings().setValue("model/package", QString::fromStdString((old_root / "sdr2hdr_image_v8").string()));
    w.rescan_models();
    for (const auto& e : w.catalog().entries) EXPECT_NE(e.package.filename().string(), "sdr2hdr_image_v8");
    ASSERT_EQ(w.retired_packages().size(), 1u);
    EXPECT_FALSE(QSettings().contains("model/package"));
    EXPECT_TRUE(app::is_beta2_package(old_root / "sdr2hdr_image_v8"));
    EXPECT_FALSE(app::is_beta2_package(m->root / "beta"));
    w.boot();
    ASSERT_TRUE(wait_for([&] { return !w.loading_model(); }));
    EXPECT_NE(w.model_package().filename().string(), "sdr2hdr_image_v8");
    EXPECT_TRUE(w.log_panel()->plain_text().contains("not opening the retired Beta 2 model"));
    // Moved aside: into a dot folder the catalog never reads.
    QString said;
    EXPECT_TRUE(app::archive_beta2(w.retired_packages().front(), &said)) << said.toStdString();
    EXPECT_TRUE(std::filesystem::exists(old_root / ".retired-beta2" / "sdr2hdr_image_v8" / "manifest.json"));
    w.rescan_models();
    EXPECT_TRUE(w.retired_packages().empty());
}

// 16 Nov 2026 (1.2.5): Check this computer judges the machine in plain words. The testers' machines:
// an RTX 4080 with 12 GB (AI fill cannot run, the rest can), an RTX 50 card with 16 GB (AI fill can,
// with the CUDA 12.8 PyTorch), and machines RUDRA cannot run on at all.
TEST(AppCheck, TheMachineIsJudgedInPlainWords) {
    app::MachineFacts f;
    f.windows = true;
    f.os = "Windows 11";
    f.windows_build = 26100;
    f.cpu_arch = "x86_64";
    f.gpus = std::vector<app::GpuFact>{{"NVIDIA GeForce RTX 4080 Laptop GPU", 11.7}};
    f.ram_gb = 32;
    f.free_gb = 120;
    f.ffmpeg = true;
    std::vector<app::CheckLine> lines = app::judge_machine(f);
    auto line = [&](const char* id) {
        for (const auto& l : lines)
            if (l.id == QLatin1String(id)) return l;
        return app::CheckLine{};
    };
    EXPECT_FALSE(app::machine_blocked(lines));
    EXPECT_EQ(line("os").level, app::CheckLevel::Ok);
    EXPECT_EQ(line("gpu").level, app::CheckLevel::Ok);
    EXPECT_EQ(line("aifill").level, app::CheckLevel::Warn);
    EXPECT_TRUE(line("aifill").note.contains("the NVIDIA GeForce RTX 4080 Laptop GPU has 12 GB")) << line("aifill").note.toStdString();
    EXPECT_TRUE(line("aifill").note.contains("Everything else in RUDRA runs"));
    f.gpus = std::vector<app::GpuFact>{{"NVIDIA GeForce RTX 5070 Ti", 15.6}};
    lines = app::judge_machine(f);
    EXPECT_EQ(line("aifill").level, app::CheckLevel::Ok);
    EXPECT_TRUE(line("aifill").note.contains("CUDA 12.8"));
    EXPECT_TRUE(app::aifill_machine_problem(f).isEmpty());
    // No GPU, little memory and disk, no ffmpeg: each said, none of them a blocker.
    f.gpus = std::vector<app::GpuFact>{};
    f.ram_gb = 4;
    f.free_gb = 0.5;
    f.ffmpeg = false;
    lines = app::judge_machine(f);
    EXPECT_FALSE(app::machine_blocked(lines));
    for (const char* id : {"gpu", "memory", "disk", "ffmpeg"}) EXPECT_EQ(line(id).level, app::CheckLevel::Warn) << id;
    EXPECT_FALSE(app::aifill_machine_problem(f).isEmpty());
    // Blockers: a 32-bit Windows, an Intel Mac.
    f.cpu_arch = "i386";
    EXPECT_TRUE(app::machine_blocked(app::judge_machine(f)));
    app::MachineFacts mac;
    mac.mac = true;
    mac.os = "macOS 14";
    mac.cpu_arch = "x86_64";
    EXPECT_TRUE(app::machine_blocked(app::judge_machine(mac)));
    mac.cpu_arch = "arm64";
    mac.ram_gb = 8;
    EXPECT_FALSE(app::machine_blocked(app::judge_machine(mac)));
    EXPECT_TRUE(app::aifill_machine_problem(mac).contains("16 GB of memory"));
    // AI fill's setup reasons, as the user reads them.
    EXPECT_TRUE(app::genfill_missing_text("AI fill: no Wan2.1-VACE-1.3B model at C:/x (run scripts/genfill_setup.sh).")
                    .startsWith("AI fill is not set up yet: its base model, Wan2.1-VACE-1.3B, is not installed"));
    EXPECT_TRUE(app::genfill_missing_text("AI fill: no Python at C:/py (run scripts/genfill_setup.sh).").contains("Check this computer"));
}

TEST(AppView, AStartOpensOnTheSdrRudraWipeAtAThousandNits) {
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_FALSE(w.session().wipe.has_value());   // the page's defaults until the app's start
    w.open_compare_view();
    ASSERT_TRUE(w.session().wipe.has_value());
    EXPECT_DOUBLE_EQ(*w.session().wipe, 0.5);
    EXPECT_EQ(w.session().wipe_left, "sdr_203");
    EXPECT_EQ(w.session().wipe_right, "model");
    EXPECT_NEAR(w.session().display_nits(), 1000.0, 1e-9);
    // 10 Dec 2026: A and B offer the plain SDR at 203 nits first; the curve's reading says what it is.
    for (QComboBox* c : w.findChildren<QComboBox*>()) {
        const int i203 = c->findData("sdr_203"), icurve = c->findData("sdr");
        if (i203 < 0) continue;
        EXPECT_EQ(c->itemText(i203), "SDR at 203 nits");
        EXPECT_EQ(c->itemText(icurve), "SDR through the curve");
        EXPECT_EQ(c->findText("SDR (original)"), -1);
    }
    EXPECT_EQ(w.findChild<QLabel*>("peakVal")->text(), "1,000");
    // 1.2.6: whatever the last run chose, the start is on the HDR 1000 monitor, A the SDR, B RUDRA.
    w.set_aces_monitor("scene");
    w.session().set_wipe_sources("model", "baseline");
    w.open_compare_view();
    EXPECT_EQ(w.aces_monitor(), "hdr1000");
    EXPECT_EQ(QSettings().value("aces/monitor").toString(), "hdr1000");
    EXPECT_EQ(w.session().wipe_left, "sdr_203");
    EXPECT_EQ(w.session().wipe_right, "model");
}


// ---------------------------------------------------------------------------
// Phase 3 step 11: the sheets, the copies, drop to open, recent shots, settings
// ---------------------------------------------------------------------------

#ifdef RUDRA_HAVE_STILL_DECODE
namespace {

std::filesystem::path decode_dir() { return std::filesystem::path(RUDRA_GOLDEN_DIR) / "decode"; }

void drop(QWidget& target, const QStringList& paths) {
    auto* mime = new QMimeData;
    QList<QUrl> urls;
    for (const auto& p : paths) urls << QUrl::fromLocalFile(p);
    mime->setUrls(urls);
    QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&target, &enter);
    QDropEvent d(QPointF(10, 10), Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&target, &d);
    delete mime;
}

QString png(const char* name) { return QString::fromStdString((decode_dir() / name).string()); }

QString last_log(app::MainWindow& w) {
    const QStringList lines = w.log_panel()->plain_text().split('\n', Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.last();
}

}  // namespace

TEST(AppCopy, TheCopiesAreThePagesTextsOfTheFrameOnScreen) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "copy");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.refresh_enabled();
    EXPECT_FALSE(w.action("copy-metrics")->isEnabled());   // !!state.metrics
    EXPECT_FALSE(w.action("copy-delivery")->isEnabled());  // no frame
    w.add_files({decode_dir() / "png8_rgb.png"});
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    w.measure_now();
    w.refresh_enabled();
    ASSERT_NE(w.measurement(), nullptr);
    EXPECT_TRUE(w.action("copy-metrics")->isEnabled());
    EXPECT_TRUE(w.action("copy-scopes")->isEnabled());
    EXPECT_TRUE(w.action("copy-delivery")->isEnabled());

    w.run("copy-metrics");
    const auto* me = w.measurement();
    EXPECT_EQ(QGuiApplication::clipboard()->text().toStdString(),
              metrics_value(me->measured.metrics, me->compose_ms).stringify());
    EXPECT_EQ(last_log(w), "copied measurements to the clipboard");
    w.run("copy-scopes");
    const json scopes = json::parse(QGuiApplication::clipboard()->text().toStdString());
    EXPECT_EQ(scopes["lo"].size(), 230u);
    EXPECT_EQ(scopes["histogram"].size(), 76u);
    EXPECT_EQ(last_log(w), "copied scope data to the clipboard");

    // Ungraded: region_ev is null; graded, it is the three regions.
    w.run("copy-delivery");
    json d = json::parse(QGuiApplication::clipboard()->text().toStdString());
    std::vector<std::string> keys;
    for (auto it = d.begin(); it != d.end(); ++it) keys.push_back(it.key());
    EXPECT_EQ(d["checkpoint"], "alpha");
    EXPECT_TRUE(d["step"].is_null());
    EXPECT_EQ(d["frame"], "png8_rgb.png");
    EXPECT_EQ(d["container"], "ACES 2065-1 (AP0)");
    EXPECT_EQ(d["diffuse_white_nits"], 203);
    EXPECT_TRUE(d["region_ev"].is_null());
    EXPECT_EQ(d["measurements"]["maxcll"], me->measured.metrics.maxcll);
    EXPECT_EQ(last_log(w), "copied delivery metadata to the clipboard");
    w.session().region_press(1, 100.0);
    w.session().region_move(130.0, false);
    w.session().region_release();
    w.run("container-linear");
    w.run("copy-delivery");
    d = json::parse(QGuiApplication::clipboard()->text().toStdString());
    ASSERT_TRUE(d["region_ev"].is_array());
    EXPECT_EQ(d["region_ev"][1]["label"], "speculars");
    EXPECT_NE(d["region_ev"][1]["ev"], 0.0);
    EXPECT_EQ(d["container"], "linear Rec.2020");
    // The text is the page's bytes for this state (core/copy_texts, held to the page).
    EXPECT_EQ(QGuiApplication::clipboard()->text().toStdString(), w.delivery_text());
}

TEST(AppCopy, SheetsAreThePagesAndAClickClosesThem) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "sheets");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.run("shortcuts");
    ASSERT_NE(w.sheet(), nullptr);
    EXPECT_TRUE(w.sheet()->isVisible());
    // 24 Nov 2026 (Ahmed, the approved mockup): a card over the dimmed window, not a window with a title bar.
    EXPECT_TRUE(w.sheet()->windowFlags().testFlag(Qt::FramelessWindowHint));
    EXPECT_EQ(w.sheet()->findChild<QLabel*>("sheetTitle")->text(), "Keyboard shortcuts");
    EXPECT_EQ(w.sheet()->findChild<QLabel*>("sheetClose")->text(), "Esc, or click anywhere, to close");
    ASSERT_NE(w.sheet()->findChild<QPushButton*>("sheetCloseBtn"), nullptr);
    QStringList heads, whats, keys;
    for (auto* l : w.sheet()->findChildren<QLabel*>()) {
        const QString role = l->property("role").toString();
        if (role == "sheet-head") heads << l->text();
        else if (role == "kbd-what") whats << l->text();
        else if (role == "kbd") keys << l->text();
    }
    // The page's rows in groups, every one in a group (no MORE), and the native F.
    // 1.5: and the timeline's native keys (J K L, I, O / M with the timeline clicked, the markers)
    EXPECT_EQ(heads, (QStringList{"VIEWER", "PLAYBACK", "TIMELINE", "SHOT", "GRADE", "EDIT"}));
    ASSERT_EQ(whats.size(), qsizetype(shortcut_sheet().size() + 5));
    for (const auto& r : shortcut_sheet()) EXPECT_EQ(whats.count(qs(r.what)), 1) << r.what;
    EXPECT_EQ(whats.count("Fit image to window"), 1);
    // Each key a keycap: "Home / End" two, "1 2 3 4" four, "B (hold)" one (and the word hold beside it).
    const QStringList caps = {QStringLiteral("B"), QStringLiteral("W"), QStringLiteral("\u2190"), QStringLiteral("\u2192"),
                              QStringLiteral("O"), QStringLiteral("M"), QStringLiteral(","), QStringLiteral("."),
                              QStringLiteral("Home"), QStringLiteral("End"), QStringLiteral("Space"), QStringLiteral("["),
                              QStringLiteral("]"), QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3"),
                              QStringLiteral("4"), QStringLiteral("P"), QStringLiteral("Z"), QStringLiteral("Y"),
                              QStringLiteral("?"), QStringLiteral("F"), QStringLiteral("J"), QStringLiteral("K"),
                              QStringLiteral("L"), QStringLiteral("I"), QStringLiteral("\u2191"), QStringLiteral("\u2193")};
    for (const QString& k : caps)
        EXPECT_EQ(keys.count(k), k == "O" || k == "M" ? 2 : 1) << k.toStdString();   // O and M: Shot and Timeline
    EXPECT_EQ(keys.size(), caps.size() + 2);
    QPointer<QDialog> first = w.sheet();
    QTest::mouseClick(first, Qt::LeftButton);
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_TRUE(first.isNull() || !first->isVisible());
    w.run("about");
    ASSERT_NE(w.sheet(), nullptr);
    bool device = false;
    const auto labels = w.sheet()->findChildren<QLabel*>();
    for (qsizetype i = 0; i + 1 < labels.size(); ++i)
        if (labels[i]->text() == "Running on") device = labels[i + 1]->text() == "CPU";   // $("device").textContent
    EXPECT_TRUE(device);
    QTest::keyClick(w.sheet(), Qt::Key_Escape);
    QApplication::processEvents();
    EXPECT_TRUE(w.sheet() == nullptr || !w.sheet()->isVisible());
}

TEST(AppOpen, ADropAddsFramesOpensAShotOrUsesAModel) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "drop");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    // Enter lights the drop zone; the drop puts it out.
    auto* dz = w.findChild<QWidget*>("dropzone");
    ASSERT_NE(dz, nullptr);
    {
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(png("png8_rgb.png"))});
        QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&w, &enter);
        EXPECT_TRUE(enter.isAccepted());
        EXPECT_EQ(dz->property("state").toString(), "hot");
        QDragLeaveEvent leave;
        QApplication::sendEvent(&w, &leave);
        EXPECT_EQ(dz->property("state").toString(), "");
    }
    // Two stills: the frames, the first shown (addFiles).
    drop(w, {png("png8_rgb.png"), png("png16_rgb.png")});
    EXPECT_EQ(w.frame_count(), 2u);
    EXPECT_EQ(w.current_index(), 0);
    EXPECT_EQ(last_log(w), "added 2 frames");
    // One more: appended, and it is the one shown.
    drop(w, {png("bmp24.bmp")});
    EXPECT_EQ(w.frame_count(), 3u);
    EXPECT_EQ(w.current_index(), 2);
    EXPECT_EQ(last_log(w), "added 1 frame");
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() && w.frame_fields()->residual.width() > 0 &&
                                      w.findChild<QLabel*>("shotCount")->text() == "3"; }));
    // A model package folder: used, the frames kept.
    drop(w, {QString::fromStdString((m->root / "beta").string())});
    ASSERT_TRUE(wait_for([&] { return !w.loading_model() && w.model_package().filename() == "beta"; }));
    EXPECT_EQ(w.frame_count(), 3u);
    // A folder of frames: that shot instead.
    drop(w, {QString::fromStdString(decode_dir().string())});
    EXPECT_GE(w.frame_count(), 10u);
    EXPECT_EQ(w.current_index(), 0);
}

// 16 Nov 2026 (1.2.5): a drop says what it cannot open, and what a one-shot drop (a folder, a
// movie, a project) leaves out, instead of passing an unknown file on as a frame that fails later.
TEST(AppOpen, ADropSaysWhatItDoesNotOpen) {
    QSettings().clear();
    app::MainWindow w(false);
    const auto dir = fresh_dir("drop-mixed");
    std::filesystem::create_directories(dir);
    const QString notes = QString::fromStdString((dir / "notes.txt").string());
    std::ofstream(dir / "notes.txt") << "not a picture";
    // A still and a text file: the still is added, the text file named.
    drop(w, {png("png8_rgb.png"), notes});
    EXPECT_EQ(w.frame_count(), 1u);
    const QString log = w.log_panel()->plain_text();
    EXPECT_TRUE(log.contains("RUDRA does not open notes.txt")) << log.toStdString();
    EXPECT_EQ(last_log(w), "added 1 frame");
    // Only a text file: nothing is added, and it is said.
    drop(w, {notes});
    EXPECT_EQ(w.frame_count(), 1u);
    EXPECT_TRUE(last_log(w).startsWith("RUDRA does not open notes.txt")) << last_log(w).toStdString();
    // A folder of frames with a still beside it: the folder is the shot, the still is said.
    drop(w, {QString::fromStdString(decode_dir().string()), png("bmp24.bmp")});
    EXPECT_GE(w.frame_count(), 10u);
    EXPECT_TRUE(w.log_panel()->plain_text().contains(
        "A folder is a shot of its own: the 1 other item dropped with it was not opened"));
    // A web link dragged in is not offered a drop.
    {
        QMimeData mime;
        mime.setUrls({QUrl("https://www.fxtdstudios.com/a.png")});
        QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        enter.setAccepted(false);
        QApplication::sendEvent(&w, &enter);
        EXPECT_FALSE(enter.isAccepted());
    }
}

TEST(AppOpen, RecentShotsNewestFirstAndClearable) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "recent");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.open_source(QString::fromStdString(decode_dir().string()));
    w.add_files({decode_dir() / "png8_rgb.png"});
    w.open_source(QString::fromStdString(decode_dir().string()));   // again: moves to the top, not twice
    const QStringList r = w.recent_sources();
    ASSERT_EQ(r.size(), 2);
    // Qt stores portable separators, including on Windows.
    EXPECT_EQ(r[0].toStdString(), decode_dir().lexically_normal().generic_string());
    EXPECT_TRUE(r[1].endsWith("png8_rgb.png"));
    // The menu: File > Open recent, the shots then Clear recent.
    QMenu* file = w.menuBar()->actions()[0]->menu();
    QMenu* recent = nullptr;
    for (QAction* a : file->actions())
        if (a->menu() && a->text() == "Open recent") recent = a->menu();
    ASSERT_NE(recent, nullptr);
    w.fill_recent();
    std::vector<QAction*> items;
    for (QAction* a : recent->actions())
        if (a->objectName().startsWith("recent:")) items.push_back(a);
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(recent->actions().last(), w.action("recent-clear"));
    EXPECT_TRUE(items[1]->text().startsWith("png8_rgb.png"));
    const std::size_t before = w.frames().size();
    items[1]->trigger();   // a still: added to the frames (and, since 19 Nov, brings its own settings back)
    EXPECT_EQ(w.frames().size(), before + 1);
    w.run("recent-clear");
    EXPECT_TRUE(w.recent_sources().isEmpty());
    EXPECT_FALSE(w.action("recent-clear")->isEnabled());
}
// 1.3.3: a new session starts on BT.1886 shoulder (Ahmed's decision, engine kDefaultSource), the curve the Source panel suggests for video.
// 1.5 row 72 (9 Dec 2026): the Source card suggests Reinhard when the shot's highlights reach near white and roll off
// softly, and Auto takes it; a shot whose highlights pile up at 255 stays on the BT.1886 shoulder. Stills with no
// colour tag (BMP), read as video frames.
TEST(AppSourceInspection, TheShotsHighlightsChooseTheSuggestedSource) {
    QSettings().clear();
    auto save = [](const std::filesystem::path& p, bool soft) {
        QImage img(320, 180, QImage::Format_RGB888);
        for (int y = 0; y < 180; ++y)
            for (int x = 0; x < 320; ++x) {
                const int t = 319 - x;
                int r = soft ? (x < 200 ? x : 254 - (t * t) / 300) : std::min(255, (x * 255) / 260);
                if (soft && x == 318 && y % 30 == 0) r = 255;   // a few isolated whites: no pile-up, nothing flat
                img.setPixel(x, y, qRgb(r, (r * 9) / 10, (r * 3) / 4));
            }
        return img.save(QString::fromStdString(p.string()));
    };
    const auto soft = fresh_dir("row72-soft"), hard = fresh_dir("row72-hard");
    std::filesystem::create_directories(soft);
    std::filesystem::create_directories(hard);
    for (int f = 1; f <= 3; ++f) {
        ASSERT_TRUE(save(soft / ("SOFT.000" + std::to_string(f) + ".bmp"), true));
        ASSERT_TRUE(save(hard / ("HARD.000" + std::to_string(f) + ".bmp"), false));
    }
    app::MainWindow w(false);
    w.open_source(QString::fromStdString(soft.string()));
    ASSERT_EQ(w.frame_count(), 3u);
    ASSERT_TRUE(wait_for([&] { return w.shot_highlights().has_value(); }, 30000));
    EXPECT_EQ(w.shot_highlights()->frames, 3);
    EXPECT_EQ(source_from_highlights(*w.shot_highlights()).curve, SourceCurve::Reinhard);
    auto* suggest = w.findChild<QLabel*>("sourceSuggest");
    ASSERT_NE(suggest, nullptr);
    ASSERT_TRUE(wait_for([&] { return suggest->text().contains("Reinhard"); })) << suggest->text().toStdString();
    EXPECT_TRUE(suggest->toolTip().contains("roll off softly")) << suggest->toolTip().toStdString();
    EXPECT_TRUE(w.run_auto().contains("roll off softly"));
    EXPECT_EQ(w.session().source_curve(), SourceCurve::Reinhard);
    // The next shot's highlights pile up at 255: the shoulder.
    w.open_source(QString::fromStdString(hard.string()));
    ASSERT_TRUE(wait_for([&] {
        return w.shot_highlights().has_value() && source_from_highlights(*w.shot_highlights()).curve == SourceCurve::Bt1886Shoulder;
    }, 30000));
    ASSERT_TRUE(wait_for([&] { return suggest->text().contains("BT.1886 shoulder"); })) << suggest->text().toStdString();
    EXPECT_TRUE(suggest->toolTip().contains("pile up at 255")) << suggest->toolTip().toStdString();
    w.run_auto();
    EXPECT_EQ(w.session().source_curve(), SourceCurve::Bt1886Shoulder);
}

TEST(AppSourceInspection, ANewSessionStartsOnBt1886Shoulder) {
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_EQ(w.session().grade.source, "bt1886_shoulder");
}

// 1.3.3 (30 Nov 2026, user feedback: "make it easier, like Nuke"): one dropped frame opens its numbered sequence, a gap
// holds the nearest frame, a folder of two sequences opens the longer when no window is up to ask, and the shot's EXR
// colourspace is the project's.
TEST(AppOpen, AFrameOpensItsSequenceLikeANukeRead) {
    QSettings().clear();
    auto save = [](const std::filesystem::path& p) {
        QImage img(32, 16, QImage::Format_RGB888);
        img.fill(qRgb(90, 120, 150));
        return img.save(QString::fromStdString(p.string()));
    };
    const auto dir = fresh_dir("nuke-sequence");
    std::filesystem::create_directories(dir);
    for (int f : {1001, 1002, 1004, 1005}) ASSERT_TRUE(save(dir / ("SH010." + std::to_string(f) + ".png")));
    app::MainWindow w(false);
    auto log_text = [&w] { return w.log_panel()->plain_text(); };
    w.open_paths({QString::fromStdString((dir / "SH010.1002.png").string())});
    EXPECT_EQ(w.frame_count(), 5u);   // 1001 to 1005, 1003 holding 1002
    EXPECT_TRUE(log_text().contains("SH010.####.png: frames 1001-1005, 5 frames; 1 missing (1003)")) << log_text().toStdString();
    EXPECT_EQ(w.current_project().source_kind, "files");
    EXPECT_EQ(w.current_project().sources.size(), 5u);

    // A folder with two sequences: the longer, said in the log.
    const auto two = fresh_dir("nuke-two");
    std::filesystem::create_directories(two);
    for (int f = 1; f <= 3; ++f) ASSERT_TRUE(save(two / ("SH020.000" + std::to_string(f) + ".png")));
    for (int f = 1; f <= 5; ++f) ASSERT_TRUE(save(two / ("SH030.000" + std::to_string(f) + ".png")));
    w.open_paths({QString::fromStdString(two.string())});
    EXPECT_EQ(w.frame_count(), 5u);
    EXPECT_TRUE(log_text().contains("SH030.####.png: 1 other sequence or still in the folder was not opened")) << log_text().toStdString();

    // Variants that differ in a number are stills, added as before.
    w.open_paths({png("png8_rgb.png"), png("png16_rgb.png")});
    EXPECT_EQ(w.frame_count(), 7u);

    // The Media panel's clip for the sequence (its first file), dragged to the picture or double-clicked: the sequence.
    w.open_media_list({QString::fromStdString((dir / "SH010.1001.png").string())});
    EXPECT_EQ(w.frame_count(), 5u);
    // ... and added to the batch from Media, the whole sequence, its gap held (PR #110 review).
    const auto out = fresh_dir("nuke-sequence-out");
    std::filesystem::create_directories(out);
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(out.string()));
    const auto before = w.batch_queue().jobs().size();
    EXPECT_EQ(w.batch_add_media({QString::fromStdString((dir / "SH010.1001.png").string())}), 1);
    ASSERT_EQ(w.batch_queue().jobs().size(), before + 1);
    const auto& job = w.batch_queue().jobs().back();
    EXPECT_EQ(job.shot.kind, "sequence");
    EXPECT_EQ(job.shot.title, "SH010.####.png");
    EXPECT_EQ(job.shot.sources.size(), 5u);
    w.batch_queue().remove({job.id});

    // An EXR shot: the colourspace row is shown, a pick is the project's and comes back with it.
    PlanarBuffer lin(3, 8, 8);
    for (float& v : lin.span()) v = 0.18f;
    const auto exr = fresh_dir("nuke-exr") / "plate.exr";
    std::filesystem::create_directories(exr.parent_path());
    ASSERT_TRUE(write_exr(exr, lin, false));
    app::MainWindow e(false);
    e.open_paths({QString::fromStdString(exr.string())});
    ASSERT_EQ(e.frame_count(), 1u);
    auto* row = e.findChild<QWidget*>("sourceExrInput");
    ASSERT_NE(row, nullptr);
    ASSERT_TRUE(wait_for([&] { return row->isVisibleTo(e.window()); })) << "the EXR colourspace row is not shown";
    EXPECT_EQ(e.current_project().exr_input, "linear_rec709");
    e.set_exr_input(ExrInput::ACEScg);
    EXPECT_EQ(e.current_project().exr_input, "acescg");
    auto* combo = e.findChild<QComboBox*>("sourceExrInputCombo");
    ASSERT_NE(combo, nullptr);
    ASSERT_TRUE(wait_for([&] { return combo->currentData().toString() == "acescg"; }));
    const auto project = exr.parent_path() / "plate.rudra";
    ASSERT_TRUE(save_project(project, e.current_project()));
    app::MainWindow back(false);
    ASSERT_TRUE(back.open_project(project));
    EXPECT_EQ(back.current_project().exr_input, "acescg");
    EXPECT_EQ(back.frame_count(), 1u);
}

#endif

TEST(AppSettings, TheWindowComesBackAsItWasLeft) {
    QSettings().clear();
    QSize left_at;
    {
        app::MainWindow w(false);
        w.set_workspace("simple");
        w.show_tab("deliver");
        w.run("rail-left");
        w.run("scopes");
        w.run("container-linear");
        w.findChild<QLineEdit*>("renderDir")->setText("/renders/show");
        w.findChild<QLineEdit*>("renderName")->setText("sh010");
        w.findChild<QComboBox*>("renderMode")->setCurrentIndex(1);
        w.findChild<QSpinBox*>("renderStart")->setValue(1001);
        w.show();
        ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
        w.resize(720, 560);   // inside the offscreen screen (800 x 800), so nothing clamps it
        QApplication::processEvents();
        left_at = w.size();   // what the window made of it (its minimum may be wider)
        w.close();   // closeEvent saves
    }
    app::MainWindow w(false);
    EXPECT_EQ(w.workspace(), "full");   // nothing restored until asked (the tests' windows start clean)
    w.restore_settings();
    EXPECT_EQ(w.workspace(), "simple");
    EXPECT_EQ(w.tab(), "deliver");
    EXPECT_FALSE(w.session().rail_left);
    EXPECT_TRUE(w.session().rail_right);
    EXPECT_FALSE(w.session().scopes_open);
    EXPECT_FALSE(w.action("rail-left")->isChecked());
    EXPECT_EQ(w.container(), "linear");
    EXPECT_EQ(w.findChild<QLineEdit*>("renderDir")->text(), "/renders/show");
    EXPECT_EQ(w.findChild<QLineEdit*>("renderName")->text(), "sh010");
    EXPECT_EQ(w.findChild<QComboBox*>("renderMode")->currentIndex(), 1);
    EXPECT_EQ(w.findChild<QSpinBox*>("renderStart")->value(), 1001);
    // The size (restoreGeometry keeps a window on its screen: the offscreen
    // one is 800 wide, narrower than the window's minimum, so the height is
    // the part that shows the round trip here).
    EXPECT_EQ(w.size().height(), left_at.height());
    QSettings().clear();
}


#ifdef RUDRA_HAVE_STILL_DECODE
// Phase 3 step 12: the scripted workflow runs end to end (with the fakes; the
// real model and the CLI comparison run in scripts/NATIVE_PHASE3_EXIT.ps1).
TEST(AppWorkflow, TheScriptedWorkflowPassesAndReportsEveryStep) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "workflow");
    const auto shot = fresh_dir("workflow-shot");
    std::filesystem::create_directories(shot);
    int k = 0;
    for (const char* f : {"png8_rgb.png", "png16_rgb.png", "bmp24.bmp", "jpeg_q92_420.jpg", "png8_grey.png"})
        std::filesystem::copy_file(decode_dir() / f, shot / ("f" + std::to_string(k++) + "_" + f));
    app::WorkflowArgs a;
    a.report = QString::fromStdString((shot / "report.json").string());
    a.package = QString::fromStdString((m->root / "beta").string());
    a.frames = QString::fromStdString(shot.string());
    a.out = QString::fromStdString((fresh_dir("workflow-out")).string());
    a.check_every = 1;
    EXPECT_EQ(app::run_workflow_check(w, a), 0);
    std::ifstream in(shot / "report.json");
    const json r = json::parse(in);
    EXPECT_EQ(r["verdict"], "PASS");
    for (const char* s : {"model", "open", "scrub", "grade", "compare", "measure", "master"})
        EXPECT_TRUE(r[s]["ok"].get<bool>()) << s;
    EXPECT_EQ(r["scrub"]["delivered"], 5);
    EXPECT_EQ(r["scrub"]["checked_against_decode"], 5);
    EXPECT_EQ(r["master"]["masters"].size(), 3u);
    // Each master names the frame, the files and the parameters the CLI takes.
    const auto& first = r["master"]["masters"][0];
    EXPECT_TRUE(std::filesystem::exists(first["exr"].get<std::string>()));
    auto q = master_request_from_json(first["params"].get<std::string>());
    ASSERT_TRUE(q);
    EXPECT_EQ(q->checkpoint, "beta");
    EXPECT_EQ(q->recovery_mode, "highlights");
    EXPECT_NEAR(q->strength, 1.2, 1e-12);
}

TEST(AppWorkflow, AnalyticWorkflowExportsWithoutLoadingAnyModel) {
    QSettings().clear();
    app::MainWindow w(false);
    const auto shot = fresh_dir("analytic-workflow-shot");
    std::filesystem::create_directories(shot);
    for (const char* file : {"png8_rgb.png", "png16_rgb.png", "bmp24.bmp"})
        std::filesystem::copy_file(decode_dir() / file, shot / file);
    app::WorkflowArgs a;
    a.analytic = true; a.check_every = 1;
    a.report = QString::fromStdString((shot / "report.json").string());
    a.frames = QString::fromStdString(shot.string());
    a.out = QString::fromStdString(fresh_dir("analytic-workflow-out").string());
    if (find_executable("ffmpeg") && find_executable("ffprobe"))
        a.movie = QString::fromStdString((std::filesystem::path(RUDRA_GOLDEN_DIR) / "video/clips/bars_709.mp4").string());
    EXPECT_EQ(app::run_workflow_check(w, a), 0);
    std::ifstream in(shot / "report.json"); const json r = json::parse(in);
    EXPECT_EQ(r["verdict"], "PASS"); EXPECT_EQ(r["mode"], "analytic");
    EXPECT_TRUE(r["model"]["skipped"].get<bool>());
    EXPECT_TRUE(r["unexpected_dialogs"].empty());
    EXPECT_TRUE(w.model_package().empty()); EXPECT_FALSE(w.using_model());
    for (const auto& master : r["master"]["masters"]) {
        std::ifstream side(master["sidecar"].get<std::string>());
        EXPECT_EQ(json::parse(side)["reconstruction"], "analytic (no model)");
    }
    if (!a.movie.isEmpty()) {
        EXPECT_TRUE(r["movie"]["ok"].get<bool>());
    }
}

TEST(AppWorkflow, StillInspectionFollowsTheDecodedFrameAndSourceReplacement) {
    QSettings().clear(); app::MainWindow w(false);
    const auto shot = fresh_dir("profile-inspection"); std::filesystem::create_directories(shot);
    QImage image(24, 16, QImage::Format_RGB32); image.fill(QColor(110, 140, 180));
    image.setColorSpace(QColorSpace::DisplayP3);
    const auto p3 = QString::fromStdString((shot / "a_p3.png").string());
    ASSERT_TRUE(image.save(p3));
    std::filesystem::copy_file(decode_dir() / "bmp24.bmp", shot / "b_untagged.bmp");
    w.open_source(QString::fromStdString(shot.string()), true);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    EXPECT_TRUE(text_of(w, "sourceInspection").contains("Display P3"));
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 1; }));
    EXPECT_TRUE(text_of(w, "sourceInspection").contains("no colour profile"));
    EXPECT_FALSE(text_of(w, "sourceInspection").contains("Display P3"));
    w.run("first");
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    EXPECT_TRUE(text_of(w, "sourceInspection").contains("Display P3"));
    w.open_source(QString::fromStdString((decode_dir() / "bmp24.bmp").string()));
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    EXPECT_FALSE(text_of(w, "sourceInspection").contains("Display P3"));
}

TEST(AppWorkflow, UnexpectedDialogFailsAndReturnsInsteadOfWaitingForAnOperator) {
    QSettings().clear(); app::MainWindow w(false);
    const auto shot = fresh_dir("workflow-dialog"); std::filesystem::create_directories(shot);
    std::filesystem::copy_file(decode_dir() / "png8_rgb.png", shot / "frame.png");
    app::WorkflowArgs a; a.analytic = true; a.timeout_ms = 3000;
    a.frames = QString::fromStdString(shot.string());
    a.report = QString::fromStdString((shot / "report.json").string());
    a.out = QString::fromStdString(fresh_dir("workflow-dialog-out").string());
    QTimer::singleShot(0, &w, [&] { QMessageBox::warning(&w, "Test export failure", "Output unavailable"); });
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(app::run_workflow_check(w, a), 1);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(3));
    std::ifstream in(shot / "report.json"); const json r = json::parse(in);
    EXPECT_EQ(r["verdict"], "FAIL"); ASSERT_EQ(r["unexpected_dialogs"].size(), 1u);
    EXPECT_EQ(r["unexpected_dialogs"][0]["text"], "Output unavailable");
    EXPECT_FALSE(r.contains("master"));
}

TEST(AppWorkflow, ExistingOutputsAndAmbiguousModesAreRefused) {
    QSettings().clear(); app::MainWindow w(false);
    const auto root = fresh_dir("workflow-refusal"); std::filesystem::create_directories(root);
    app::WorkflowArgs a; a.analytic = true; a.frames = QString::fromStdString(decode_dir().string());
    a.out = QString::fromStdString(root.string());
    a.report = QString::fromStdString((root / "report.json").string());
    std::ofstream(root / "keep.txt") << "keep";
    EXPECT_EQ(app::run_workflow_check(w, a), 1);
    std::ifstream in(root / "report.json"); const json r = json::parse(in);
    EXPECT_FALSE(r["arguments"]["ok"].get<bool>());
    EXPECT_EQ(app::run_workflow_check(w, a), 1); // existing report remains intact
    std::ifstream unchanged(root / "report.json"); EXPECT_EQ(json::parse(unchanged), r);
    a.report = QString::fromStdString((root / "ambiguous.json").string());
    a.out = QString::fromStdString((root / "fresh").string()); a.package = "research-package";
    EXPECT_EQ(app::run_workflow_check(w, a), 1);
    EXPECT_FALSE(std::filesystem::exists(root / "fresh"));
    EXPECT_TRUE(std::filesystem::exists(root / "keep.txt"));
}
#endif

namespace {   // outside the still decoder's block: the live-scan tests use it too
bool have_ffmpeg() { return rudra::find_executable("ffmpeg") && rudra::find_executable("ffprobe"); }
}  // namespace

#ifdef RUDRA_HAVE_STILL_DECODE
// Phase 4 step 11: a movie is a shot, read a frame at a time; its exports go to
// the queue as batch.py queues, shown in the queue window to their end.
namespace {
std::filesystem::path movie(const char* clip) { return std::filesystem::path(RUDRA_GOLDEN_DIR) / "video" / "clips" / clip; }
}  // namespace

TEST(AppVideo, AMovieOpensAsAShotAndScrubs) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "movie");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    // A drop of a movie opens it as its own shot.
    drop(w, {QString::fromStdString(movie("bars_709.mp4").string())});
    ASSERT_TRUE(w.shot_is_video());
    EXPECT_EQ(w.frame_count(), 6u);
    EXPECT_EQ(w.shot_title(), "bars_709.mp4");
    ASSERT_TRUE(w.shot_video()->stream.has_value());
    EXPECT_TRUE(text_of(w, "sourceInspection").contains("Reported source:"));
    EXPECT_TRUE(text_of(w, "sourceInspection").contains("bt709"));
    EXPECT_EQ(w.frame_name(0), "bars_709_000001");
    EXPECT_EQ(w.frame_name(5), "bars_709_000006");
    EXPECT_TRUE(last_log(w).startsWith("opened bars_709.mp4: 6 frames at 23.976"));
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() && w.frame_fields()->residual.width() == 64; }));
    EXPECT_EQ(text_of(w, "shotTitle"), "bars_709.mp4");
    EXPECT_TRUE(text_of(w, "shotSub").contains("6 frames") && text_of(w, "shotSub").contains("23.976 fps")) << text_of(w, "shotSub").toStdString();
    // Scrub to the last frame: extracted on demand, delivered as itself.
    w.run("last");
    ASSERT_TRUE(wait_for([&] { return w.current_index() == 5 && std::filesystem::is_regular_file(w.frames()[5]); }));
    EXPECT_EQ(w.frames()[5].filename(), "000005.png");   // the Studio's cache name
    // A folder after it: no longer a movie.
    w.open_source(QString::fromStdString(decode_dir().string()));
    EXPECT_FALSE(w.shot_is_video());
    EXPECT_TRUE(text_of(w, "sourceInspection").contains("Still / frame sequence"));
    EXPECT_EQ(w.frame_name(0), w.frames()[0].filename().string());
}

TEST(AppVideo, TheExportTilesQueueAMovieAndTheQueueWindowFollowsIt) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "export-movie");
    ASSERT_TRUE(use(w, m->root / "beta"));
    w.set_use_model(true);   // the model's export: the fakes cannot run it, so it fails below
    const auto out = fresh_dir("export-movie-out");
    std::filesystem::create_directories(out);
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(out.string()));
    w.findChild<QLineEdit*>("renderName")->setText("sh010");
    // Stills: the video tiles are shown, not offered.
    w.add_files({decode_dir() / "png8_rgb.png"});
    w.open_export_sheet();
    auto* sheet = static_cast<app::ExportSheet*>(w.findChild<QDialog*>("exportSheet"));
    ASSERT_NE(sheet, nullptr);
    EXPECT_FALSE(sheet->findChild<QWidget*>("hdr10")->isEnabled());
    sheet->pick("hdr10");
    EXPECT_EQ(sheet->picked(), "exr-aces");
    sheet->close();
    // A movie: the tiles are live, the sheet says what the file will be.
    w.open_source(QString::fromStdString(movie("h264_709_audio.mp4").string()));
    ASSERT_TRUE(w.shot_is_video());
    w.open_export_sheet();
    EXPECT_TRUE(sheet->findChild<QWidget*>("hdr10")->isEnabled());
    sheet->pick("hdr10");
    EXPECT_EQ(sheet->picked(), "hdr10");
    EXPECT_EQ(text_of(*sheet, "exportFrames"), "All 6, as a movie with its audio");
    EXPECT_TRUE(text_of(*sheet, "exportDest").endsWith("sh010.mp4"));
    EXPECT_EQ(text_of(*sheet, "exportSignal"), "PQ · Rec.2020 · HEVC 10-bit · HDR10 metadata");
    // ProRes 4444: the finishing master, a .mov; PQ, ACEScct or LogC4.
    EXPECT_FALSE(sheet->findChild<QWidget*>("exportEncodingRow")->isVisibleTo(sheet));   // HDR10: no encoding row
    EXPECT_TRUE(sheet->findChild<QWidget*>("prores4444")->isEnabled());
    sheet->pick("prores4444");
    EXPECT_EQ(sheet->picked(), "prores4444");
    EXPECT_TRUE(sheet->findChild<QWidget*>("exportEncodingRow")->isVisibleTo(sheet));
    EXPECT_EQ(sheet->video_format(), "prores4444");
    EXPECT_TRUE(text_of(*sheet, "exportDest").endsWith("sh010.mov"));
    EXPECT_EQ(text_of(*sheet, "exportSignal"), "PQ · Rec.2020 · ProRes 4444");
    sheet->set_encoding("logc4");
    EXPECT_EQ(sheet->video_format(), "prores4444_logc4");
    EXPECT_TRUE(text_of(*sheet, "exportDest").endsWith("sh010_logc4.mov"));
    EXPECT_EQ(text_of(*sheet, "exportSignal"), "LogC4 · ARRI Wide Gamut 4 · ProRes 4444 · scene-referred");
    EXPECT_TRUE(sheet->findChild<QLabel*>("exportHint")->isVisibleTo(sheet));
    sheet->pick("prores");
    sheet->set_encoding("acescct");
    EXPECT_EQ(sheet->video_format(), "prores422hq_acescct");
    EXPECT_EQ(text_of(*sheet, "exportSignal"), "ACEScct · AP1 · ProRes 422 HQ 10-bit · scene-referred");
    sheet->set_encoding("pq");
    EXPECT_EQ(sheet->video_format(), "prores422hq");
    sheet->pick("ffv1rgb16");
    EXPECT_EQ(sheet->video_format(), "ffv1rgb16");
    EXPECT_TRUE(text_of(*sheet, "exportDest").endsWith("sh010.mkv"));
    EXPECT_TRUE(text_of(*sheet, "exportSignal").contains("lossless 16-bit RGB"));
    EXPECT_FALSE(sheet->findChild<QWidget*>("exportEncodingRow")->isVisibleTo(sheet));
    sheet->pick("hdr10");
    EXPECT_EQ(sheet->video_format(), "hdr10");
    sheet->export_now();
    // The queue file, in batch.py's format, beside the master to be.
    const auto queue = out / "sh010.hdr10.queue.json";
    ASSERT_TRUE(std::filesystem::exists(queue)) << status_of(w).toStdString();
    {
        std::ifstream in(queue);
        const json q = json::parse(in);
        EXPECT_EQ(q["version"], 1);
        EXPECT_EQ(std::filesystem::path(q["defaults"]["checkpoint"].get<std::string>()).filename(), "manifest.json");
        EXPECT_EQ(q["jobs"][0]["options"]["format"], "hdr10");
        // The app's settings travel with the export.
        const auto settings = std::filesystem::path(q["jobs"][0]["options"]["grade"].get<std::string>());
        EXPECT_EQ(settings.filename(), "sh010.mp4.settings.json");
        auto g = master_request_from_json([&] {
            std::ifstream f(settings);
            std::stringstream ss;
            ss << f.rdbuf();
            return ss.str();
        }());
        ASSERT_TRUE(g);
        EXPECT_FALSE(g->analytic);
        EXPECT_EQ(g->checkpoint, "beta");
        EXPECT_EQ(std::filesystem::path(q["jobs"][0]["output"].get<std::string>()), out / "sh010.mp4");
        EXPECT_TRUE(rudra::load_queue(queue).ok());   // what the Python and the native runner both read
    }
    auto* qw = w.findChild<QDialog*>("queueWindow");
    ASSERT_NE(qw, nullptr);
    EXPECT_TRUE(qw->isVisible());
    // The fakes cannot run a package, so the job fails; the window says why and offers Resume.
    // Row 51 (7 Dec 2026): up to 2 minutes, and a timeout says where the job stood. Run alone three times on 7 Dec, the
    // test program's first queue ran for over a minute before its job failed, the next two for under 10 s; the full
    // run's 10 s wait had failed.
    ASSERT_TRUE(wait_for([&] { return !w.video_queues().running() && app::read_queue_state(queue).status == "failed"; }, 120000))
        << app::read_queue_state(queue).status << " / " << app::read_queue_state(queue).phase << " / "
        << app::read_queue_state(queue).error << " / log: " << last_log(w).toStdString();
    static_cast<app::QueueWindow*>(qw)->refresh();
    auto* row = qw->findChild<QWidget*>("queueRow");
    ASSERT_NE(row, nullptr);
    EXPECT_TRUE(row->findChild<QLabel*>("queueStatus")->text().startsWith("Failed: ")) << row->findChild<QLabel*>("queueStatus")->text().toStdString();
    EXPECT_TRUE(row->findChild<QPushButton*>("queueResume")->isVisibleTo(qw));
    EXPECT_FALSE(row->findChild<QPushButton*>("queueStop")->isVisibleTo(qw));
    // The same name again: refused, nothing written (the first queue stays the only one).
    EXPECT_TRUE(w.queue_video_export("hdr10"));   // no master yet, so a second queue is allowed ...
    EXPECT_TRUE(std::filesystem::exists(out / "sh010.hdr10 2.queue.json"));   // ... under its own name
    ASSERT_TRUE(wait_for([&] { return !w.video_queues().running(); }, 120000));
    { std::ofstream(out / "sh010.mp4") << "x"; }
    EXPECT_FALSE(w.queue_video_export("hdr10"));
    EXPECT_TRUE(last_log(w).contains("already there"));
    // Kept between runs.
    w.save_settings();
    app::MainWindow w2(false);
    w2.restore_settings();
    EXPECT_EQ(w2.video_queues().entries().size(), 2u);
    // The words a row gives each state.
    app::QueueJobState st;
    st.status = "running", st.phase = "inference", st.frames_done = 12, st.frames_total = 240;
    EXPECT_EQ(app::QueueWindow::describe(st, false, true), "Reconstructing, frame 12 of 240");
    st.status = "interrupted";
    EXPECT_EQ(app::QueueWindow::describe(st, false, false), "Stopped; Resume starts this clip again");
    st.status = "complete";
    EXPECT_EQ(app::QueueWindow::describe(st, false, false), "Complete, QC passed");
    QSettings().clear();
}

// Row 71 (9 Dec 2026): a queue that cannot start says why in the Log, instead of reading "pending" for ever.
TEST(AppVideo, AQueueThatCannotStartSaysWhyInTheLog) {
    QSettings().clear();
    app::MainWindow w(false);
    const auto dir = fresh_dir("queue-cannot-start");
    std::filesystem::create_directories(dir);
    const auto q = dir / "broken.queue.json";
    { std::ofstream(q) << "{ not json"; }
    w.video_queues().run({q, "broken"}, {});
    ASSERT_TRUE(wait_for([&] { return w.log_panel()->plain_text().contains("broken.queue.json stopped: "); }, 20000))
        << w.log_panel()->plain_text().toStdString();
}
#endif

// ---- Projects, autosave, updates, help (product items 3 to 5) --------------

// The Log's last line (last_log above is only in builds with still decode).
QString log_tail(app::MainWindow& w) {
    const QStringList lines = w.log_panel()->plain_text().split('\n', Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.last();
}

TEST(AppProject, SaveAndOpenBringTheGradeAndTheModelBack) {
    QSettings().clear();
    const auto dir = fresh_dir("project");
    std::filesystem::path saved;
    std::string params;
    {
        app::MainWindow w(false);
        auto m = fake_models(w, "project-a");
        ASSERT_TRUE(use(w, m->root / "gamma"));
        w.set_use_model(true);   // the project runs the model: opening it brings that model back
        EXPECT_EQ(w.windowTitle(), "RUDRA");
        w.run("strength-up");
        w.run("mode-shadows");
        w.run("preserve");
        w.run("container-linear");
        w.session().peak_input(1.25);
        params = w.session().params_json();
        ASSERT_TRUE(w.save_project_to(dir / "my shot"));
        saved = w.project_path();
        EXPECT_EQ(saved, dir / "my shot.rudra");
        EXPECT_FALSE(w.project_dirty());
        EXPECT_EQ(w.windowTitle(), QString::fromUtf8("my shot.rudra[*] — RUDRA"));
        EXPECT_FALSE(w.isWindowModified());
        EXPECT_EQ(w.recent_sources().value(0).toStdString(), saved.generic_string());   // File > Open recent has it
        w.run("strength-up");
        EXPECT_TRUE(w.project_dirty());
        EXPECT_TRUE(w.isWindowModified());
    }
    app::MainWindow w(false);
    auto m = fake_models(w, "project-b");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    ASSERT_TRUE(w.open_project(saved));
    EXPECT_EQ(w.session().params_json(), params);
    EXPECT_EQ(w.session().container, "linear");
    EXPECT_DOUBLE_EQ(w.session().peak_ev, 1.25);
    // The project's model, not the one in use.
    ASSERT_TRUE(wait_for([&] { return !w.loading_model() && w.model_package().filename() == "gamma"; }));
    EXPECT_FALSE(w.project_dirty());
    EXPECT_EQ(w.project_path(), saved);
    EXPECT_TRUE(log_tail(w).contains("opened project") || w.log_panel()->plain_text().contains(
                                                              "opened project"));
    // Undo goes back to the grade before the project.
    w.run("undo");
    EXPECT_NE(w.session().params_json(), params);
    // A project from a newer RUDRA is refused, and says why; the session stays.
    const std::string now = w.session().params_json();
    std::ofstream(dir / "newer.rudra") << R"({"rudra_project": 99})";
    EXPECT_FALSE(w.open_project(dir / "newer.rudra"));
    EXPECT_TRUE(log_tail(w).contains("newer RUDRA")) << log_tail(w).toStdString();
    EXPECT_EQ(w.session().params_json(), now);
    EXPECT_EQ(w.project_path(), saved);
    // A headroom project is refused before changing the current shot/grade.
    Project headroom;
    headroom.grade.headroom_policy = HeadroomPolicy::Bt1886V1;
    headroom.source_kind = "movie"; headroom.sources = {dir / "headroom.mkv"};
    headroom.grade.source = "bt1886";
    headroom.anchor = headroom.carry_chroma = headroom.settle_grain = headroom.grade.clip_fill = false;
    ASSERT_TRUE(save_project(dir / "headroom.rudra", headroom));
    const bool was_dirty = w.project_dirty();
    EXPECT_FALSE(w.open_project(dir / "headroom.rudra"));
    EXPECT_TRUE(log_tail(w).contains("headroom projects")) << log_tail(w).toStdString();
    EXPECT_EQ(w.session().params_json(), now);
    EXPECT_EQ(w.project_path(), saved);
    EXPECT_EQ(w.project_dirty(), was_dirty);
    // A dropped project opens like File > Open project.
    w.open_paths({QString::fromStdString(saved.string())});
    EXPECT_EQ(w.session().params_json(), params);
}

TEST(AppProject, TheSessionIsAutosavedAndTheLastOneReopens) {
    QSettings().clear();
    const auto dir = fresh_dir("autosave");
    const auto file = dir / "autosave" / "last-session.rudra";
    std::string params;
    {
        app::MainWindow w(false);
        auto m = fake_models(w, "autosave-a");
        ASSERT_TRUE(use(w, m->root / "alpha"));
        w.set_use_model(true);
        w.set_autosave_path(file, 30);
        EXPECT_TRUE(w.reopen_path().empty());
        EXPECT_FALSE(w.action("reopen-session")->isEnabled());
        w.run("mode-highlights");
        ASSERT_TRUE(wait_for([&] { return std::filesystem::exists(file); }));
        EXPECT_TRUE(w.project_path().empty());   // the autosave is not the project
        EXPECT_EQ(w.windowTitle(), "RUDRA");
        // A change just before the window closes is saved by the close.
        w.run("strength-down");
        params = w.session().params_json();
        w.show();
        w.close();
    }
    auto q = load_project(file);
    ASSERT_TRUE(q) << q.error().message;
    EXPECT_EQ(q->grade.mode, "highlights");
    // The next run keeps that session aside before writing its own.
    app::MainWindow w(false);
    auto m = fake_models(w, "autosave-b");
    ASSERT_TRUE(use(w, m->root / "beta"));
    w.set_autosave_path(file, 30);
    EXPECT_EQ(w.reopen_path(), dir / "autosave" / "previous-session.rudra");
    EXPECT_FALSE(std::filesystem::exists(file));
    w.refresh_enabled();
    EXPECT_TRUE(w.action("reopen-session")->isEnabled());
    w.run("reopen-session");
    EXPECT_EQ(w.session().params_json(), params);
    EXPECT_TRUE(w.project_path().empty());
    EXPECT_TRUE(w.project_dirty());   // unsaved work until it is saved as a project
    ASSERT_TRUE(wait_for([&] { return !w.loading_model() && w.model_package().filename() == "alpha"; }));
    ASSERT_TRUE(wait_for([&] { return std::filesystem::exists(file); }));   // and autosaved again
}

TEST(AppProject, AProjectOpenedWhileAModelLoadsGetsItsOwnModel) {
    // A .rudra dropped or double-clicked while the start-up model still loads:
    // the project's model follows that load instead of being refused, and a
    // save meanwhile still names the project's model.
    QSettings().clear();
    const auto dir = fresh_dir("project-queued");
    std::filesystem::path saved;
    {
        app::MainWindow w(false);
        auto m = fake_models(w, "queued-a");
        ASSERT_TRUE(use(w, m->root / "gamma"));
        w.set_use_model(true);
        ASSERT_TRUE(w.save_project_to(dir / "g.rudra"));
        saved = w.project_path();
    }
    app::MainWindow w(false);
    auto m = fake_models(w, "queued-b");
    w.use_model(m->root / "alpha");   // not waited for
    ASSERT_TRUE(w.loading_model());
    ASSERT_TRUE(w.open_project(saved));
    EXPECT_EQ(w.current_project().package.filename(), "gamma");
    ASSERT_TRUE(wait_for([&] { return !w.loading_model() && w.model_package().filename() == "gamma"; }));
    EXPECT_EQ(w.current_project().package.filename(), "gamma");
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(AppProject, TheShotAndTheFrameComeBack) {
    QSettings().clear();
    const auto dir = fresh_dir("project-shot");
    std::filesystem::create_directories(dir);
    std::filesystem::path saved;
    std::size_t count = 0;
    {
        app::MainWindow w(false);
        auto m = fake_models(w, "shot-a");
        ASSERT_TRUE(use(w, m->root / "alpha"));
        w.open_source(QString::fromStdString(decode_dir().string()), true);
        count = w.frame_count();
        ASSERT_GE(count, 3u);
        w.run("next");
        w.run("next");
        ASSERT_TRUE(w.save_project_to(dir / "folder.rudra"));
        auto p = load_project(dir / "folder.rudra");
        ASSERT_TRUE(p);
        EXPECT_EQ(p->source_kind, "folder");
        EXPECT_EQ(p->frame, 2);
    }
    app::MainWindow w(false);
    auto m = fake_models(w, "shot-b");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    ASSERT_TRUE(w.open_project(dir / "folder.rudra"));
    EXPECT_EQ(w.frame_count(), count);
    EXPECT_EQ(w.current_index(), 2);
    EXPECT_FALSE(w.project_dirty());
    // Stills added to the frames are saved by name, in order.
    w.run("close");
    w.add_files({decode_dir() / "png8_rgb.png", decode_dir() / "png8_rgb.png"});
    ASSERT_TRUE(w.save_project_to(dir / "stills.rudra"));
    auto p = load_project(dir / "stills.rudra");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->source_kind, "files");
    EXPECT_EQ(p->sources.size(), 2u);
    // Footage that has gone is named, and the grade still opens.
    std::ofstream(dir / "gone.rudra") << R"({"rudra_project": 1, "shot": {"kind": "folder", "sources": [{"path": "/nowhere/plates"}]}, "grade": {"mode": "off"}})";
    ASSERT_TRUE(w.open_project(dir / "gone.rudra"));
    EXPECT_EQ(w.frame_count(), 0u);
    EXPECT_EQ(w.session().grade.mode, "off");
    EXPECT_TRUE(w.log_panel()->plain_text().contains("the project's footage is missing: /nowhere/plates"));
}
#endif

TEST(AppUpdates, VersionsCompareAsSemverSays) {
    using app::compare_versions;
    EXPECT_EQ(compare_versions("0.9.0", "0.9.0"), 0);
    EXPECT_EQ(compare_versions("v0.9.0", "0.9.0"), 0);
    EXPECT_GT(compare_versions("0.9.0", "0.9.0-beta.5"), 0);   // a release is newer than its betas
    EXPECT_GT(compare_versions("0.9.0-beta.10", "0.9.0-beta.9"), 0);
    EXPECT_GT(compare_versions("0.9.0-beta.6", "0.9.0-beta.5"), 0);
    EXPECT_GT(compare_versions("0.9.0-rc.1", "0.9.0-beta.12"), 0);
    EXPECT_GT(compare_versions("0.10.0", "0.9.9"), 0);
    EXPECT_GT(compare_versions("1.0.0-alpha.1", "1.0.0-alpha"), 0);
    EXPECT_LT(compare_versions("1.0.0-alpha.1", "1.0.0-alpha.beta"), 0);   // numeric before alphanumeric
    EXPECT_EQ(compare_versions("1.0.0+build.7", "1.0.0"), 0);
    EXPECT_LT(compare_versions("0.9.0-beta.5", "0.9.1-beta.1"), 0);
}

TEST(AppUpdates, TheNewestReleaseForThisChannel) {
    const std::string feed = R"([
        {"tag_name": "v0.9.0-beta.7", "html_url": "u7", "prerelease": true, "draft": true},
        {"tag_name": "v0.9.0-beta.6", "html_url": "u6", "prerelease": true},
        {"tag_name": "v0.8.2", "html_url": "u82", "prerelease": false},
        {"tag_name": "nightly", "html_url": "un", "prerelease": true},
        {"tag_name": "v0.9.0-beta.10", "html_url": "u10", "prerelease": true}])";
    const auto beta = app::newest_release(feed, true);
    ASSERT_TRUE(beta);
    EXPECT_EQ(beta->version, "0.9.0-beta.10");   // the draft and the non-version tag are skipped
    EXPECT_EQ(beta->url, "u10");
    const auto release = app::newest_release(feed, false);
    ASSERT_TRUE(release);
    EXPECT_EQ(release->version, "0.8.2");
    EXPECT_FALSE(app::newest_release("{\"message\": \"rate limited\"}", true));
    EXPECT_FALSE(app::newest_release("not json", true));
    EXPECT_TRUE(app::is_prerelease("0.9.0-beta.5"));
    EXPECT_FALSE(app::is_prerelease("0.9.0"));
}

TEST(AppUpdates, TheCheckSaysWhatIsNewer) {
    const QString keep = QCoreApplication::applicationVersion();
    QCoreApplication::setApplicationVersion("0.9.0-beta.5");
    const auto dir = fresh_dir("updates");
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "feed.json") << R"([{"tag_name": "v0.9.0-beta.6", "html_url": "https://example.test/b6", "prerelease": true}])";
    app::MainWindow w(false);
    w.set_updates_feed(QUrl::fromLocalFile(QString::fromStdString((dir / "feed.json").string())).toString());
    std::optional<QString> line;
    w.check_for_updates(false, [&](const QString& l) { line = l; });
    ASSERT_TRUE(wait_for([&] { return line.has_value(); }));
    EXPECT_EQ(*line, "RUDRA 0.9.0-beta.6 is available (this is 0.9.0-beta.5): https://example.test/b6");
    EXPECT_EQ(w.update_url(), "https://example.test/b6");
    EXPECT_EQ(w.statusBar()->currentMessage(), *line);
    // Up to date.
    QCoreApplication::setApplicationVersion("0.9.0-beta.6");
    line.reset();
    w.check_for_updates(false, [&](const QString& l) { line = l; });
    ASSERT_TRUE(wait_for([&] { return line.has_value(); }));
    EXPECT_EQ(*line, "RUDRA is up to date (0.9.0-beta.6)");
    EXPECT_TRUE(w.update_url().isEmpty());
    // No network: said, not thrown.
    w.set_updates_feed(QUrl::fromLocalFile(QString::fromStdString((dir / "absent.json").string())).toString());
    line.reset();
    w.check_for_updates(false, [&](const QString& l) { line = l; });
    ASSERT_TRUE(wait_for([&] { return line.has_value(); }));
    EXPECT_TRUE(line->startsWith("update check failed")) << line->toStdString();
    // Once a day at most, and never when turned off.
    QSettings().setValue("updates/auto", false);
    QSettings().remove("updates/last");
    w.maybe_check_for_updates();
    EXPECT_FALSE(QSettings().contains("updates/last"));
    QSettings().setValue("updates/auto", true);
    w.maybe_check_for_updates();
    EXPECT_TRUE(QSettings().contains("updates/last"));
    QCoreApplication::setApplicationVersion(keep);
}

#include <QJsonDocument>
#include <iterator>

#include "ofx_install.hpp"

// 26 Nov 2026: Help > Install the OFX plug-in for Resolve and Nuke. The package's ofx/ folder (a stand-in here),
// copied into the OFX folder (a folder of the test's own, so no administrator), the plug-in's settings file
// written for this RUDRA, Nuke's toolbar files and init.py line added once; again, nothing is copied.
TEST(AppHelp, InstallTheOfxPlugInCopiesItWritesItsSettingsAndNukesIcon) {
    namespace fs = std::filesystem;
    const fs::path root = fresh_dir("ofx_install");
    const fs::path shipped = root / "app" / "ofx" / "RUDRA.ofx.bundle";
    fs::create_directories(shipped / "Contents" / "Resources");
    std::ofstream(shipped / "Contents" / "Resources" / "version.txt") << "1.3.2\n";
    fs::create_directories(root / "app" / "ofx" / "nuke");
    std::ofstream(root / "app" / "ofx" / "nuke" / "menu.py") << "# menu\n";
    qputenv("RUDRA_OFX_APP_DIR", QString::fromStdString((root / "app").string()).toUtf8());
    qputenv("RUDRA_OFX_PLUGIN_DIR", QString::fromStdString((root / "OFX" / "Plugins").string()).toUtf8());
    qputenv("RUDRA_OFX_ENGINE_CONFIG", QString::fromStdString((root / "cfg" / "ofx_engine.json").string()).toUtf8());
    qputenv("RUDRA_NUKE_HOME", QString::fromStdString((root / "nuke").string()).toUtf8());
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_EQ(w.action("install-ofx")->text(), "Install the OFX plug-in for Resolve and Nuke\u2026");
    const QString said = w.install_ofx(false);
    if (said.startsWith("Close ")) GTEST_SKIP() << said.toStdString();   // a host is open on this computer
    EXPECT_TRUE(said.contains("RUDRA SDR to HDR 1.3.2 is in")) << said.toStdString();
    EXPECT_EQ(app::ofx_bundle_version(root / "OFX" / "Plugins" / "RUDRA.ofx.bundle"), "1.3.2");
    EXPECT_TRUE(fs::is_regular_file(root / "cfg" / "ofx_engine.json"));
    EXPECT_TRUE(fs::is_regular_file(root / "nuke" / "RUDRA" / "menu.py"));
    auto init = [&] {
        std::ifstream f(root / "nuke" / "init.py");
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    EXPECT_TRUE(app::nuke_init_has_rudra(init()));
    const std::string once = init();
    w.install_ofx(false);   // installed already: the settings again, nothing copied, init.py as it was
    EXPECT_EQ(init(), once);
    // 25 Dec 2026: another build of the same version is not the installed one, and replaces it.
    const fs::path installed = root / "OFX" / "Plugins" / "RUDRA.ofx.bundle";
    EXPECT_EQ(app::ofx_installed(shipped, installed), app::OfxInstalled::Same);
    std::ofstream(shipped / "Contents" / "RUDRA.ofx") << "built again";
    EXPECT_EQ(app::ofx_installed(shipped, installed), app::OfxInstalled::Older);
    w.install_ofx(false);
    EXPECT_EQ(app::ofx_installed(shipped, installed), app::OfxInstalled::Same);
    for (const char* v : {"RUDRA_OFX_APP_DIR", "RUDRA_OFX_PLUGIN_DIR", "RUDRA_OFX_ENGINE_CONFIG", "RUDRA_NUKE_HOME"}) qunsetenv(v);
    std::filesystem::remove_all(root);
}

// 20 Dec 2026: Help > Install the After Effects and Premiere Pro plug-in. The package's RUDRA.aex or RUDRA.plugin (a stand-in here)
// into Adobe's MediaCore folder (a folder of the test's own, so no administrator); again, it is already there; a changed
// file is replaced; a package without one says so.
TEST(AppHelp, InstallTheAdobePlugInCopiesItOnceAndReplacesADifferentOne) {
    namespace fs = std::filesystem;
    const fs::path root = fresh_dir("adobe_install");
#ifdef __APPLE__   // 25 Dec 2026: a bundle, in RUDRA.app/Contents/PlugIns
    const fs::path app = root / "MacOS", shipped = root / "PlugIns" / "adobe" / "RUDRA.plugin", code = fs::path("Contents") / "MacOS" / "RUDRA";
    fs::create_directories(app);
    fs::create_directories(shipped / "Contents" / "Resources");
    std::ofstream(shipped / "Contents" / "Resources" / "RUDRA.rsrc", std::ios::binary) << "PiPL";
#else
    const fs::path app = root / "app", shipped = root / "app" / "adobe" / "RUDRA.aex", code;
#endif
    const auto binary = [&](const fs::path& plugin) { return code.empty() ? plugin : plugin / code; };
    fs::create_directories(binary(shipped).parent_path());
    std::ofstream(binary(shipped), std::ios::binary) << "a stand-in for the plug-in";
    qputenv("RUDRA_ADOBE_APP_DIR", QString::fromStdString(app.string()).toUtf8());
    qputenv("RUDRA_ADOBE_PLUGIN_DIR", QString::fromStdString((root / "MediaCore" / "FXTD").string()).toUtf8());
    qputenv("RUDRA_OFX_ENGINE_CONFIG", QString::fromStdString((root / "cfg" / "ofx_engine.json").string()).toUtf8());   // not the user's
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_EQ(w.action("install-adobe")->text(), "Install the After Effects and Premiere Pro plug-in\u2026");
    QString said = w.install_adobe(false);
    if (said.startsWith("Close ")) GTEST_SKIP() << said.toStdString();   // an Adobe app is open on this computer
    EXPECT_TRUE(said.contains("RUDRA SDR to HDR is in")) << said.toStdString();
    const fs::path installed = root / "MediaCore" / "FXTD" / shipped.filename();
    EXPECT_EQ(app::adobe_installed(shipped, installed), app::OfxInstalled::Same);
    EXPECT_TRUE(said.contains("AI fill: ")) << said.toStdString();
    EXPECT_TRUE(fs::is_regular_file(root / "cfg" / "ofx_engine.json"));   // 23 Dec 2026: what AI fill runs on
    fs::remove(root / "cfg" / "ofx_engine.json");
    said = w.install_adobe(false);
    EXPECT_TRUE(said.contains("already in")) << said.toStdString();
    EXPECT_TRUE(fs::is_regular_file(root / "cfg" / "ofx_engine.json"));   // written again: AI fill may be set up since
    std::ofstream(binary(installed), std::ios::binary) << "an older build";
    EXPECT_EQ(app::adobe_installed(shipped, installed), app::OfxInstalled::Older);
    said = w.install_adobe(false);
    EXPECT_EQ(app::adobe_installed(shipped, installed), app::OfxInstalled::Same) << said.toStdString();
    fs::remove_all(shipped);
    EXPECT_TRUE(w.install_adobe(false).contains("carries no After Effects"));
    for (const char* v : {"RUDRA_ADOBE_APP_DIR", "RUDRA_ADOBE_PLUGIN_DIR", "RUDRA_OFX_ENGINE_CONFIG"}) qunsetenv(v);
    std::filesystem::remove_all(root);
}

TEST(AppHelp, TheAdobeHostsAreReadAndTheCopyCommandTargetsMediaCore) {
    EXPECT_EQ(app::adobe_hosts_running({"explorer.exe", "AfterFX.exe", "Adobe Premiere Pro.exe", "Resolve.exe"}),
              (std::vector<std::string>{"AfterFX.exe", "Adobe Premiere Pro.exe"}));
    EXPECT_TRUE(app::adobe_hosts_running({"Code.exe"}).empty());
    // A Mac's `ps -o comm=` gives whole paths.
    const std::string ae = "/Applications/Adobe After Effects 2026/Adobe After Effects 2026.app/Contents/MacOS/After Effects";
    const std::string pr = "/Applications/Adobe Premiere Pro 2026/Adobe Premiere Pro 2026.app/Contents/MacOS/Adobe Premiere Pro 2026";
    EXPECT_EQ(app::adobe_hosts_running({"/sbin/launchd", ae, pr}), (std::vector<std::string>{ae, pr}));
    const auto cmd = app::elevated_file_copy_command("C:/pkg/adobe/RUDRA.aex", "C:/Program Files/Adobe/Common/Plug-ins/7.0/MediaCore/FXTD",
                                                     "C:/tmp/err.txt");
    ASSERT_FALSE(cmd.empty());
    std::string all;
    for (const auto& a : cmd) all += a + " ";
    EXPECT_NE(all.find("RUDRA.aex"), std::string::npos);
    EXPECT_NE(all.find("MediaCore"), std::string::npos);
#ifdef __APPLE__
    EXPECT_NE(all.find("rm -rf"), std::string::npos);
    EXPECT_NE(all.find("xattr -dr com.apple.quarantine"), std::string::npos);
    EXPECT_EQ(app::system_adobe_dir(), "/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/FXTD");
#endif
#ifdef _WIN32
    EXPECT_EQ(cmd.front(), "powershell.exe");
    EXPECT_NE(app::system_adobe_dir().string().find("MediaCore"), std::string::npos);
#endif
}

TEST(AppHelp, TheOfxInstallsVersionsAndHostsAreRead) {
    EXPECT_EQ(app::ofx_hosts_running({"explorer.exe", "Nuke15.1.exe", "Resolve.exe", "Code.exe"}),
              (std::vector<std::string>{"Nuke15.1.exe", "Resolve.exe"}));
    app::OfxEngineSettings s;
    s.cli = "rudra-native", s.package = "RUDRA_ACES_2", s.runtime = "onnxruntime", s.device = "dml";
    const QJsonObject j = QJsonDocument::fromJson(QByteArray::fromStdString(app::ofx_engine_json(s))).object();
    EXPECT_EQ(j.value("device").toString(), "dml");
    EXPECT_FALSE(j.contains("genfill"));
    // 1.3.2: AI fill's paths, and Florence-2 for Suggest prompt only when it is set up.
    s.genfill = app::OfxEngineSettings::GenFill{"py", "repo", "base", "lora", {}};
    QJsonObject g = QJsonDocument::fromJson(QByteArray::fromStdString(app::ofx_engine_json(s))).object().value("genfill").toObject();
    EXPECT_EQ(g.value("lora").toString(), "lora");
    EXPECT_FALSE(g.contains("florence"));
    s.genfill->florence = "models/Florence-2-base";
    g = QJsonDocument::fromJson(QByteArray::fromStdString(app::ofx_engine_json(s))).object().value("genfill").toObject();
    EXPECT_EQ(g.value("florence").toString(), "models/Florence-2-base");
    const auto c = app::elevated_copy_command("/a b/RUDRA.ofx.bundle", "/OFX/Plugins", "/tmp/e");
    ASSERT_FALSE(c.empty());
#ifdef _WIN32
    EXPECT_EQ(c[0], "powershell.exe");
    EXPECT_NE(c.back().find("Copy-Item -LiteralPath '"), std::string::npos);
#elif defined(__APPLE__)
    EXPECT_EQ(c[0], "osascript");
    EXPECT_NE(c.back().find("with administrator privileges"), std::string::npos);
    EXPECT_NE(c.back().find("xattr -dr com.apple.quarantine '/OFX/Plugins/RUDRA.ofx.bundle'"), std::string::npos);   // the copy only
#else
    EXPECT_EQ(c[0], "pkexec");
#endif
}

TEST(AppHelp, GettingStartedTheGuideAndTips) {
    QSettings().clear();
    app::MainWindow w(false);
    w.run("getting-started");
    ASSERT_NE(w.sheet(), nullptr);
    EXPECT_EQ(w.sheet()->windowTitle(), "Getting started");
    auto* pages = w.sheet()->findChild<QStackedWidget*>("guidePages");
    auto* next = w.sheet()->findChild<QPushButton*>("guideNext");
    auto* back = w.sheet()->findChild<QPushButton*>("guideBack");
    ASSERT_NE(pages, nullptr);
    ASSERT_NE(next, nullptr);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(pages->count(), 5);
    EXPECT_EQ(pages->currentIndex(), 0);
    EXPECT_FALSE(back->isEnabled());
    if (const auto capture = qEnvironmentVariable("RUDRA_GUIDE_CAPTURE"); !capture.isEmpty()) {
        w.sheet()->resize(980, 640);
        QCoreApplication::processEvents();
        ASSERT_TRUE(w.sheet()->grab().save(capture));
    }
    next->click();
    EXPECT_EQ(pages->currentIndex(), 1);
    back->click();
    EXPECT_EQ(pages->currentIndex(), 0);
    auto* deliver = w.sheet()->findChild<QPushButton*>("guideStep4");
    ASSERT_NE(deliver, nullptr);
    deliver->click();
    EXPECT_EQ(pages->currentIndex(), 4);
    EXPECT_EQ(next->text(), "Start working");
    EXPECT_TRUE(deliver->isChecked());
    // Clicking instructional content no longer dismisses the guide.
    QMouseEvent click(QEvent::MouseButtonPress, QPointF(20, 20), QPointF(20, 20),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w.sheet(), &click);
    EXPECT_TRUE(w.sheet()->isVisible());
    next->click();
    EXPECT_FALSE(w.sheet()->isVisible());
    w.run("getting-started");
    EXPECT_EQ(w.sheet()->findChild<QStackedWidget*>("guidePages")->currentIndex(), 0);
    w.sheet()->findChild<QPushButton*>("guideClose")->click();
    EXPECT_FALSE(w.sheet()->isVisible());
    w.run("getting-started");
    QTest::keyClick(w.sheet(), Qt::Key_Escape);
    EXPECT_FALSE(w.sheet()->isVisible());
    // Once per edition of the steps: a beta user (who saw the old ones) sees RUDRA 1.0's once.
    QSettings().setValue("help/gettingStartedShown", true);
    w.show_getting_started_once();
    EXPECT_EQ(QSettings().value("help/gettingStarted").toInt(), 2);
    EXPECT_EQ(app::MainWindow::user_guide_url(), QStringLiteral("https://www.fxtdstudios.com/rudra-docs/"));
    EXPECT_EQ(w.action("user-guide")->shortcut(), QKeySequence(Qt::Key_F1));
    EXPECT_EQ(w.action("save-project")->shortcut(), QKeySequence(QKeySequence::Save));
    // Every control a new user asks about says what it does.
    for (const char* id : {"mode", "renderDir", "renderName", "renderMode", "btnMaster", "btnReprocess", "calibrate"}) {
        QWidget* c = w.findChild<QWidget*>(id);
        ASSERT_NE(c, nullptr) << id;
        EXPECT_FALSE(c->toolTip().isEmpty()) << id;
    }
    for (auto* s : w.findChildren<QSlider*>()) EXPECT_FALSE(s->toolTip().isEmpty()) << s->objectName().toStdString();
}

#ifdef RUDRA_HAVE_STILL_DECODE
// The 10 Oct 2026 review: "masters default to the analytic inverse" must be
// true of the app. By default nothing runs a model: no package is needed to
// open, view and master, and a loaded one is not called until it is turned on.
TEST(AppAnalytic, TheDefaultRunsNoModelAndSaysSo) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "analytic");
    EXPECT_FALSE(w.using_model());
    EXPECT_FALSE(w.action("use-model")->isChecked());
    EXPECT_EQ(w.findChild<QLabel*>("reconstructionMode")->text(), "Analytic reconstruction");
    // No package at all: the shot opens and its fields are the analytic ones
    // (with the clip fill off: since 12 Oct 2026 it fills clipped pixels
    // through the fields, and these test frames clip).
    ASSERT_TRUE(w.model_package().empty());
    w.session().grade.clip_fill = false;
    w.open_source(QString::fromStdString(decode_dir().string()), true);
    ASSERT_GE(w.frame_count(), 3u);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    const Fields* f = w.frame_fields();
    for (float v : f->residual.span()) ASSERT_EQ(v, 0.0f);
    for (float v : f->highlight.span()) ASSERT_EQ(v, 0.0f);
    // A master with no package: written, and its sidecar and EXR say how.
    const auto root = fresh_dir("analytic-master");
    std::filesystem::create_directories(root);
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(root.string()));
    w.findChild<QLineEdit*>("renderName")->setText("plain");
    w.findChild<QComboBox*>("renderMode")->setCurrentIndex(0);   // the frame on screen
    EXPECT_TRUE(w.action("master")->isEnabled());
    w.run("master");
    ASSERT_TRUE(wait_for([&] { return !w.mastering() && status_of(w).startsWith("Rendered"); })) << status_of(w).toStdString();
    std::ifstream sc(root / "plain.json");
    const json sidecar = json::parse(sc);
    EXPECT_EQ(sidecar["reconstruction"], "analytic (no model)");
    EXPECT_EQ(sidecar["checkpoint"], "");
    // A package loaded in the background is not called while analytic.
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.current_index() == 1 && w.frame_fields() != nullptr; }));
    QTest::qWait(50);
    EXPECT_EQ(*m->calls["alpha"], 0);
    EXPECT_EQ(w.frame_fields()->residual.at(0, 0, 0), 0.0f);
    // Turned on: the model runs, the frame on screen is composed again, and it is remembered.
    w.run("use-model");
    EXPECT_TRUE(w.using_model());
    EXPECT_TRUE(w.action("use-model")->isChecked());
    EXPECT_EQ(w.findChild<QLabel*>("reconstructionMode")->text(), "AI-assisted: alpha");
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() && w.frame_fields()->residual.at(0, 0, 0) == 0.1f; }));
    EXPECT_GE(*m->calls["alpha"], 1);
    EXPECT_TRUE(QSettings().value("model/use").toBool());
    EXPECT_TRUE(w.current_project().use_model);
    w.run("use-model");
    EXPECT_FALSE(w.using_model());
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() && w.frame_fields()->residual.at(0, 0, 0) == 0.0f; }));
}
#endif

#ifdef RUDRA_HAVE_STILL_DECODE
// 16 Nov 2026, the 1.2.4 feedback: "Use the model" remembered on (an older version's setting) with no
// reconstruction package anywhere (none is offered since the ACES 2 lock, 1.2.0) held every Open back
// for good, while the learned ACES 2.0 model sat ready. It is turned off and the shot opens; turned on
// again with nothing to load, it stays off and says so.
TEST(AppModels, UseTheModelWithNoPackageAnywhereDoesNotHoldTheShotBack) {
    QSettings().clear();
    QSettings().setValue("firstRun/done", true);
    QSettings().setValue("model/use", true);
    {
        // Mid-session (no boot): the Open itself lets go of the setting.
        app::MainWindow w(false);
        w.set_model_roots({fresh_dir("stuck-open")});
        ASSERT_TRUE(w.using_model());   // as the settings left it
        w.session().grade.clip_fill = false;
        w.open_source(QString::fromStdString(decode_dir().string()), true);
        EXPECT_GE(w.frame_count(), 3u);
        EXPECT_FALSE(w.using_model());
        EXPECT_FALSE(QSettings().value("model/use").toBool());
        EXPECT_TRUE(w.log_panel()->plain_text().contains("turned off, so shots open"));
    }
    QSettings().setValue("model/use", true);
    app::MainWindow w(false);
    w.set_model_roots({fresh_dir("stuck-boot-a"), fresh_dir("stuck-boot-b")});
    w.boot();
    EXPECT_FALSE(w.using_model());
    EXPECT_FALSE(w.action("use-model")->isChecked());
    EXPECT_FALSE(QSettings().value("model/use").toBool());
    EXPECT_EQ(w.findChild<QLabel*>("reconstructionMode")->text(), "Analytic reconstruction");
    w.session().grade.clip_fill = false;
    w.open_source(QString::fromStdString(decode_dir().string()), true);
    EXPECT_GE(w.frame_count(), 3u);
    EXPECT_FALSE(w.log_panel()->plain_text().contains("Open a model package first"));
    // A click on it with nothing to load: refused, unticked, said.
    w.run("use-model");
    EXPECT_FALSE(w.using_model());
    EXPECT_FALSE(w.action("use-model")->isChecked());
    EXPECT_FALSE(QSettings().value("model/use").toBool());
    EXPECT_TRUE(w.log_panel()->plain_text().contains("Use the model stays off"));
}
#endif

// 16 Nov 2026 (1.2.5, the signing policy's privacy rule): the once-a-day update check is said in the
// Help menu and turned off there; the installer writes the same setting (native/app/windows/rudra.iss).
TEST(AppUpdates, TheDailyCheckIsShownAndCanBeTurnedOff) {
    QSettings().clear();
    {
        app::MainWindow w(false);
        ASSERT_NE(w.action("auto-updates"), nullptr);
        EXPECT_TRUE(w.action("auto-updates")->isCheckable());
        EXPECT_TRUE(w.action("auto-updates")->isChecked());   // on by default, as before
        w.run("auto-updates");
        EXPECT_FALSE(QSettings().value("updates/auto").toBool());
        EXPECT_FALSE(w.action("auto-updates")->isChecked());
        // Off: the start does not ask GitHub (no date is written for a check that did not happen).
        w.maybe_check_for_updates();
        EXPECT_FALSE(QSettings().value("updates/last").isValid());
    }
    // The installer's "false" (a string in the registry) reads as off too.
    QSettings().setValue("updates/auto", QStringLiteral("false"));
    app::MainWindow w2(false);
    EXPECT_FALSE(w2.action("auto-updates")->isChecked());
    w2.run("auto-updates");
    EXPECT_TRUE(QSettings().value("updates/auto").toBool());
    EXPECT_TRUE(w2.action("auto-updates")->isChecked());
    QSettings().clear();
}

#ifdef RUDRA_HAVE_STILL_DECODE
// Playback with the model (10 Oct 2026): inference ahead of the playhead, a
// smaller copy while playing, the stopped frame inferred again at full size;
// a movie decoded in order by one ffmpeg.
TEST(AppPlayback, PlaysWithTheModelAndRefinesWhereItStops) {
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "playback");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.set_use_model(true);
    w.set_playback_side(8);   // every decode frame is larger: all proxies while playing
    EXPECT_TRUE(w.action("playback-side-960")->isChecked() == false);
    w.open_source(QString::fromStdString(decode_dir().string()), true);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    w.run("play");
    ASSERT_TRUE(w.playing());
    ASSERT_TRUE(wait_for([&] { return w.frame_proxy(); }));   // what plays is the proxy
    QTest::qWait(400);
    w.run("play");   // stop
    EXPECT_FALSE(w.playing());
    const auto st = w.playback_stats();
    EXPECT_GE(st.shown, 3) << "frames shown while playing";
    EXPECT_TRUE(w.log_panel()->plain_text().contains("the model at 8 px while playing"));
    EXPECT_TRUE(log_tail(w).startsWith("played ")) << log_tail(w).toStdString();
    // Stopped: the frame on screen is inferred again at full size.
    ASSERT_TRUE(wait_for([&] { return !w.frame_proxy(); }));
    // The settings are kept.
    EXPECT_EQ(QSettings().value("playback/side").toInt(), 8);
    w.run("playback-side-256");
    EXPECT_EQ(w.playback_side(), 256);
    EXPECT_TRUE(w.action("playback-side-256")->isChecked());
    w.run("playback-side-960");
    EXPECT_EQ(w.playback_side(), 960);
    EXPECT_TRUE(w.action("playback-side-960")->isChecked());
}

// 1.3.2 (user feedback): a click on the timeline shows that frame at once, also while the shot plays (playback
// stops: it used to carry on over the frame asked for on the learned and headroom routes).
TEST(AppPlayback, AClickOnTheTimelineShowsThatFrameWhilePlaying) {
    QSettings().clear();
    Window win("full");   // 1600 x 1000, shown: the timeline has its width
    auto& w = win.w;
    w.open_source(QString::fromStdString(decode_dir().string()), true);
    ASSERT_TRUE(wait_for([&] { return !w.frames().empty() && w.presented_index() == 0; }));
    const int n = int(w.frames().size());
    ASSERT_GE(n, 3);
    QWidget* scrub = w.findChild<QWidget*>("scrub");   // ScrubBar has no Q_OBJECT: found as a QWidget
    ASSERT_NE(scrub, nullptr);
    ASSERT_GT(scrub->width(), 10);
    w.run("play");
    ASSERT_TRUE(w.playing());
    QTest::mouseClick(scrub, Qt::LeftButton, Qt::NoModifier, QPoint(scrub->width() - 1, scrub->height() / 2));
    EXPECT_FALSE(w.playing());
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == n - 1; })) << w.presented_index();
    // And without playing: the middle.
    QTest::mouseClick(scrub, Qt::LeftButton, Qt::NoModifier, QPoint(scrub->width() / 2, scrub->height() / 2));
    ASSERT_TRUE(wait_for([&] { return std::abs(w.presented_index() - (n - 1) / 2) <= 1; })) << w.presented_index();
    QSettings().clear();
}

// 1.5 (4 Dec 2026): the viewer-style timeline (A). In and out from the chips, a marker from the key (Shift+M: no
// note), counted under the timeline, play stops at the out with Loop off, and the in/out and markers come back with the shot.
TEST(AppTimeline, TheTimelineMarksPlaysAndRemembers) {
    QSettings().clear();
    const QString shot = QString::fromStdString(decode_dir().string());
    {
        Window win("full");
        auto& w = win.w;
        w.open_source(shot, true);
        ASSERT_TRUE(wait_for([&] { return !w.frames().empty() && w.presented_index() == 0; }));
        const int n = int(w.frames().size());
        ASSERT_GE(n, 4);
        auto* bar = dynamic_cast<app::ScrubBar*>(w.findChild<QWidget*>("scrub"));
        ASSERT_NE(bar, nullptr);
        EXPECT_FALSE(bar->compact());
        EXPECT_FALSE(win.shown(win.get("timelineKey")));   // 1.5 final: View > Timeline key
        EXPECT_FALSE(win.shown(win.get("timelineMarkIn")));   // 1.5 final, second audit: I and O mark; the strip shows them
        EXPECT_TRUE(win.shown(win.get("timelineCount")));
        // the measures kept per frame (the tooltip reads them), and a paint without trouble
        bar->set_measure(1, 3.5, 11.0);
        EXPECT_DOUBLE_EQ(bar->clipped_at(1), 3.5);
        EXPECT_DOUBLE_EQ(bar->crushed_at(1), 11.0);
        EXPECT_FALSE(bar->grab().isNull());
        // in at 1, out at 2
        QTest::keyClick(bar, Qt::Key_Right);
        ASSERT_TRUE(wait_for([&] { return w.presented_index() == 1; }));
        w.findChild<QPushButton*>("timelineMarkIn")->click();
        QTest::keyClick(bar, Qt::Key_Right);
        ASSERT_TRUE(wait_for([&] { return w.presented_index() == 2; }));
        w.findChild<QPushButton*>("timelineMarkOut")->click();
        EXPECT_EQ(bar->in_point(), 1);
        EXPECT_EQ(bar->out_point(), 2);
        EXPECT_TRUE(w.findChild<QPushButton*>("timelineMarkIn")->text().endsWith("01:00:00:01"));
        EXPECT_TRUE(w.findChild<QLabel*>("timelineInOut")->text().endsWith("2 f"));
        EXPECT_TRUE(w.findChild<QLabel*>("timelinePosition")->text().contains("frame 3 of"));
        // a marker at the playhead, no note asked
        QTest::keyClick(bar, Qt::Key_M, Qt::ShiftModifier);
        ASSERT_EQ(bar->markers().size(), 1u);
        EXPECT_EQ(bar->markers()[0].frame, 2);
        EXPECT_TRUE(w.findChild<QLabel*>("timelineMarkerCount")->text().startsWith("1 marker "));
        // Loop off: play from the in stops at the out
        w.findChild<QPushButton*>("timelineLoop")->setChecked(false);
        w.run("play");
        ASSERT_TRUE(wait_for([&] { return !w.playing(); }, 20000));
        EXPECT_EQ(w.presented_index(), 2);
        // 1.5: Deliver's Frames: in to out renders frames 2..3 only (the shot's own numbers), the whole shot otherwise
        {
            auto* range = w.findChild<QComboBox*>("renderRange");
            ASSERT_NE(range, nullptr);
            range->setCurrentIndex(1);
            EXPECT_TRUE(w.deliver_ranged());
            EXPECT_EQ(w.deliver_range(), (std::pair<int, int>{1, 2}));
            const auto out = std::filesystem::temp_directory_path() / ("rudra-range-" + std::to_string(QCoreApplication::applicationPid()));
            std::filesystem::remove_all(out);
            std::filesystem::create_directories(out);
            w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(out.string()));
            w.findChild<QLineEdit*>("renderName")->setText("ranged");
            w.findChild<QComboBox*>("renderMode")->setCurrentIndex(1);   // sequence
            w.findChild<QSpinBox*>("renderStart")->setValue(1);
            w.master();
            ASSERT_TRUE(wait_for([&] { return !w.mastering(); }, 60000));
            EXPECT_FALSE(std::filesystem::exists(out / "ranged.000001.exr"));
            EXPECT_TRUE(std::filesystem::exists(out / "ranged.000002.exr")) << log_tail(w).toStdString();
            EXPECT_TRUE(std::filesystem::exists(out / "ranged.000003.exr"));
            EXPECT_FALSE(std::filesystem::exists(out / "ranged.000004.exr"));
            range->setCurrentIndex(0);
            EXPECT_FALSE(w.deliver_ranged());
            std::filesystem::remove_all(out);
        }
        // 1.5: and the timeline goes into the project
        {
            const QJsonObject tl = w.tl_json();
            EXPECT_EQ(tl.value("in").toInt(), 1);
            EXPECT_EQ(tl.value("out").toInt(), 2);
            EXPECT_EQ(tl.value("markers").toArray().size(), 1);
        }
        // the graph's key hides a curve
        auto* key = w.findChild<QPushButton*>("timelineKeyClipped");
        ASSERT_NE(key, nullptr);
        key->setChecked(false);
        EXPECT_FALSE(bar->lane_visible(app::ScrubBar::Highlights));
        key->setChecked(true);
    }
    {   // the same shot again: its in/out and marker are back
        Window win("full");
        auto& w = win.w;
        w.open_source(shot, true);
        ASSERT_TRUE(wait_for([&] { return !w.frames().empty() && w.presented_index() == 0; }));
        auto* bar = dynamic_cast<app::ScrubBar*>(w.findChild<QWidget*>("scrub"));
        ASSERT_NE(bar, nullptr);
        EXPECT_EQ(bar->in_point(), 1);
        EXPECT_EQ(bar->out_point(), 2);
        ASSERT_EQ(bar->markers().size(), 1u);
        EXPECT_EQ(bar->markers()[0].frame, 2);
    }
    QSettings().clear();
}

// Simple keeps the short timeline: no key, shuttle or chips, the compact bar.
TEST(AppTimeline, SimpleKeepsTheShortTimeline) {
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    w.set_workspace("simple");
    auto* bar = dynamic_cast<app::ScrubBar*>(w.findChild<QWidget*>("scrub"));
    ASSERT_NE(bar, nullptr);
    EXPECT_TRUE(bar->compact());
    EXPECT_FALSE(win.shown(win.get("timelineKey")));
    EXPECT_FALSE(win.shown(win.get("timelineMarkIn")));
    EXPECT_EQ(win.box(win.get("transport"))[3], 68);
    w.set_workspace("full");
    EXPECT_FALSE(bar->compact());
    EXPECT_EQ(win.box(win.get("transport"))[3], 68);   // 1.5 final, second audit: one row (was 160, 240)
    QSettings().clear();
}

TEST(AppPlayback, TheMovieDecoderSkipsAheadWithoutStalling) {
    if (!rudra::find_executable("ffmpeg") || !rudra::find_executable("ffprobe")) GTEST_SKIP() << "no ffmpeg";
    const auto clip = std::filesystem::path(RUDRA_GOLDEN_DIR) / "video" / "clips" / "bars_709.mp4";
    auto seq = open_sequence(clip.string());
    ASSERT_TRUE(seq);
    const int n = seq->count();
    ASSERT_GE(n, 6);
    // Two frames of room: a skip of four would wait on a full buffer if the
    // frames behind it were kept.
    auto f = app::MovieFeeder::start(clip, *seq->fps, 0, n, 0, 2);
    ASSERT_TRUE(f) << f.error().message;
    ASSERT_TRUE((*f)->take(0));
    QElapsedTimer t;
    t.start();
    auto img = (*f)->take(5, 3000);
    ASSERT_TRUE(img);
    EXPECT_LT(t.elapsed(), 2500);
    EXPECT_FALSE((*f)->take(2, 10));   // behind: not from here
    // Stopped: a waiter is released at once.
    (*f)->stop();
    EXPECT_FALSE((*f)->take(n - 1, 3000));
}

TEST(AppPlayback, RealtimeAnalyticMovieRestoresPausedFrame) {
    if (!rudra::find_executable("ffmpeg") || !rudra::find_executable("ffprobe")) GTEST_SKIP() << "no ffmpeg";
    const auto dir = fresh_dir("playback-analytic");
    std::filesystem::create_directories(dir);
    const auto clip = dir / "proxy.mp4";
    const auto made = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=640x360:r=24:d=2",
                                         "-c:v", "libx264", "-colorspace", "bt709", "-color_trc", "bt709",
                                         "-color_primaries", "bt709", clip.string()});
    ASSERT_TRUE(made && made->exit_code == 0);
    QSettings().clear();
    app::MainWindow w(false);
    w.open_source(QString::fromStdString(clip.string()));
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0 && w.frame_sdr(); }, 30000));
    ASSERT_EQ(w.frame_sdr()->width(), 640);
    w.run("play");
    ASSERT_TRUE(wait_for([&] { return w.playback_stats().shown >= 2 && w.frame_proxy(); }, 30000));
    EXPECT_EQ(w.frame_sdr()->width(), 512);
    w.run("play");
    const int stop = w.current_index();
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == stop && !w.frame_proxy(); }, 30000));
    EXPECT_EQ(w.frame_sdr()->width(), 640);
}

TEST(AppPlayback, AMovieIsDecodedInOrderWhilePlaying) {
    if (!rudra::find_executable("ffmpeg") || !rudra::find_executable("ffprobe")) GTEST_SKIP() << "no ffmpeg";
    QSettings().clear();
    app::MainWindow w(false);
    auto m = fake_models(w, "playback-movie");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    const auto clip = std::filesystem::path(RUDRA_GOLDEN_DIR) / "video" / "clips" / "bars_709.mp4";
    w.open_source(QString::fromStdString(clip.string()));
    ASSERT_GE(w.frame_count(), 3u);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    w.set_playback_realtime(false);   // every frame, for the count below
    w.run("play");
    ASSERT_TRUE(wait_for([&] { return w.playback_stats().shown >= int(w.frame_count()) - 1; }, 8000));
    w.run("play");
    const QString log = w.log_panel()->plain_text();
    EXPECT_FALSE(log.contains("playback decodes frame by frame")) << log.toStdString();
    EXPECT_TRUE(log.contains("; analytic"));   // the default reconstruction plays too
}

// 11 Dec 2026 (Ahmed's log: an untagged AI movie's Clean compression copy, "played 0 frames in 9.0 s" three times): a
// movie that tags no colour (no matrix, no range: AI video, web downloads, Clean compression's FFV1 copy of one) is
// decoded in order like any other, with the per-frame path's pixels, and starting the decoder reads nothing of the
// movie when the shot's stream is passed in. It ran ffprobe over every frame on the UI thread, then refused the movie.
#include "rudra/media/still.hpp"   // the paused path's decoder, for the pixel check
TEST(AppPlayback, AnUntaggedMovieIsDecodedInOrderAndStartsAtOnce) {
    if (!rudra::find_executable("ffmpeg") || !rudra::find_executable("ffprobe")) GTEST_SKIP() << "no ffmpeg";
    const auto dir = fresh_dir("playback-untagged");
    std::filesystem::create_directories(dir);
    const auto clip = dir / "untagged_clean.mkv";
    const auto made = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=320x192:r=25:d=2",
                                          "-pix_fmt", "yuv420p10le", "-c:v", "ffv1", clip.string()});
    ASSERT_TRUE(made && made->exit_code == 0);
    auto seq = open_sequence(clip.string());
    ASSERT_TRUE(seq) << seq.error().message;
    ASSERT_TRUE(seq->stream);
    EXPECT_FALSE(seq->stream->color_space);   // the case: the matrix is not tagged
    if (seq->stream->pix_fmt != "yuv420p10le")   // a 2025 git build of ffmpeg wrote yuv420p when asked for 10 bits
        GTEST_SKIP() << "the ffmpeg on PATH wrote " << seq->stream->pix_fmt << " when asked for yuv420p10le";
    const int n = seq->count();
    ASSERT_GE(n, 40);
    QElapsedTimer t;
    t.start();
    auto f = app::MovieFeeder::start(clip, *seq->fps, 10, n, 0, 4, seq->stream);
    ASSERT_TRUE(f) << f.error().message;
    EXPECT_LT(t.elapsed(), 1000);   // the decoder is started; nothing of the movie is read first
    auto img = (*f)->take(10, 4000);
    ASSERT_TRUE(img);
    ASSERT_EQ(img->width(), 320);
    ASSERT_EQ(img->height(), 192);
    // The paused path's pixels: both are ffmpeg's own conversion to RGB, whatever the movie tags.
    auto file = sequence_frame_file(*seq, 10);
    ASSERT_TRUE(file) << file.error().message;
    auto still = decode_sdr_file(*file);
    ASSERT_TRUE(still) << still.error().message;
    const auto a = img->buffer().span();
    const auto b = still->rgb.buffer().span();
    ASSERT_EQ(a.size(), b.size());
    float worst = 0.0f;
    for (std::size_t i = 0; i < a.size(); ++i) worst = std::max(worst, std::abs(a[i] - b[i]));
    EXPECT_LT(worst, 1.0f / 1023.0f) << "the stream's pix_fmt '" << seq->stream->pix_fmt << "', the paused frame "
                                     << file->string() << " read at " << still->bits << " bits";
    (*f)->stop();
    // The high-rate preparation stage runs once on the decoder worker and
    // preserves the same RGB samples as applying the operation after take().
    auto prepare = [](SdrImage& frame) {
        for (auto& value : frame.buffer().span()) value *= 0.5f;
    };
    std::atomic<int> prepared_count{0};
    auto prepared = app::MovieFeeder::start(clip, *seq->fps, 10, n, 0, 4, seq->stream, [&](SdrImage& frame) {
        prepare(frame);
        ++prepared_count;
    });
    ASSERT_TRUE(prepared);
    EXPECT_TRUE((*prepared)->prepared());
    auto cooked = (*prepared)->take(10, 4000);
    ASSERT_TRUE(cooked);
    EXPECT_GE(prepared_count.load(), 4);
    prepare(*img);
    ASSERT_EQ(cooked->buffer().span().size(), a.size());
    EXPECT_TRUE(std::equal(a.begin(), a.end(), cooked->buffer().span().begin()));
    EXPECT_TRUE((*prepared)->take(16, 4000));
    (*prepared)->stop();
    auto tail = app::MovieFeeder::start(clip, *seq->fps, n - 1, n, 0, 4, seq->stream, prepare);
    ASSERT_TRUE(tail);
    EXPECT_TRUE((*tail)->take(n - 1, 4000));
    (*tail)->stop();
    // Without the stream: its headers are read (no frame), and it decodes the same way.
    auto g = app::MovieFeeder::start(clip, *seq->fps, 0, n, 0, 4);
    ASSERT_TRUE(g) << g.error().message;
    EXPECT_TRUE((*g)->take(0, 4000));
    (*g)->stop();
}

// The window: Play on an untagged movie decodes it in order, not frame by frame, and frames are shown.
TEST(AppPlayback, AnUntaggedMoviePlaysInOrderInTheWindow) {
    if (!rudra::find_executable("ffmpeg") || !rudra::find_executable("ffprobe")) GTEST_SKIP() << "no ffmpeg";
    QSettings().clear();
    const auto dir = fresh_dir("playback-untagged-window");
    std::filesystem::create_directories(dir);
    const auto clip = dir / "untagged.mkv";
    const auto made = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=320x192:r=25:d=2",
                                          "-pix_fmt", "yuv420p", "-c:v", "ffv1", clip.string()});
    ASSERT_TRUE(made && made->exit_code == 0);
    app::MainWindow w(false);
    w.open_source(QString::fromStdString(clip.string()));
    ASSERT_GE(w.frame_count(), 40u);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    w.set_playback_realtime(false);   // every frame, for the count below
    w.run("play");
    ASSERT_TRUE(wait_for([&] { return w.playback_stats().shown >= 20; }, 8000));
    w.run("play");
    const QString log = w.log_panel()->plain_text();
    EXPECT_FALSE(log.contains("playback decodes frame by frame")) << log.toStdString();
    QSettings().clear();
}
#endif

#ifdef RUDRA_HAVE_STILL_DECODE
// The default export (10 Oct 2026): analytic, with the grade, no package needed.
TEST(AppVideo, AnAnalyticMovieExportRunsWithoutAModelAndCarriesTheGrade) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false);
    ASSERT_FALSE(w.using_model());
    const auto out = fresh_dir("export-analytic");
    std::filesystem::create_directories(out);
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(out.string()));
    w.findChild<QLineEdit*>("renderName")->setText("plain");
    w.open_source(QString::fromStdString(movie("h264_709.mp4").string()));
    ASSERT_TRUE(w.shot_is_video());
    w.run("mode-highlights");
    ASSERT_TRUE(w.queue_video_export("hlg")) << last_log(w).toStdString();
    const auto queue = out / "plain.hlg.queue.json";
    ASSERT_TRUE(wait_for([&] { return !w.video_queues().running() && app::read_queue_state(queue).status == "complete"; }, 60000))
        << app::read_queue_state(queue).status;
    std::ifstream in(out / "plain.mp4.json");
    const json rep = json::parse(in);
    EXPECT_EQ(rep["reconstruction"], "analytic (no model)");
    EXPECT_EQ(rep["recovery_mode"], "highlights");
    EXPECT_TRUE(rep["checkpoint"].is_null());
    // Held steady within a shot (the default), as playback holds it.
    std::ifstream qf(queue);
    EXPECT_EQ(json::parse(qf)["jobs"][0]["options"]["temporal-smoothing"], 0.25);
    EXPECT_DOUBLE_EQ(rep["temporal_smoothing"].get<double>(), 0.25);
    EXPECT_TRUE(rep.contains("temporal"));
}

TEST(AppVideo, EveryMovieDeliveryEncodingCompletesWithoutAModel) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false);
    const auto out = fresh_dir("all-movie-encodings");
    std::filesystem::create_directories(out);
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(out.string()));
    w.open_source(QString::fromStdString(movie("h264_709.mp4").string()));
    ASSERT_TRUE(w.shot_is_video());
    for (const char* format : {"hdr10", "hlg", "ffv1rgb16", "rgb16mov", "prores422hq", "prores4444",
                               "prores422hq_acescct", "prores422hq_logc4",
                               "prores4444_acescct", "prores4444_logc4"}) {
        SCOPED_TRACE(format);
        const QString name = QString::fromLatin1(format);
        w.findChild<QLineEdit*>("renderName")->setText(name);
        ASSERT_TRUE(w.queue_video_export(name)) << last_log(w).toStdString();
        QString outputName = name;
        if (name.endsWith("_acescct")) outputName += "_acescct";
        else if (name.endsWith("_logc4")) outputName += "_logc4";
        const auto queue = out / (outputName.toStdString() + "." + format + ".queue.json");
        ASSERT_TRUE(wait_for([&] { return !w.video_queues().running() && app::read_queue_state(queue).status == "complete"; }, 60000))
            << app::read_queue_state(queue).status << " " << last_log(w).toStdString();
    }
}
#endif

#ifdef RUDRA_HAVE_STILL_DECODE
// Temporal consistency while playing (10 Oct 2026): a shot whose frames hardly
// change but whose shadow weight jumps frame to frame plays with the weight
// held, as its export holds it; stopped, the frame shows its own; off, every
// frame plays with its own.
TEST(AppPlayback, PlayingHoldsTheShadowWeightAcrossTheShot) {
    QSettings().clear();
    const auto dir = fresh_dir("steady-frames");
    std::filesystem::create_directories(dir);
    for (int i = 0; i < 12; ++i) {
        QImage img(64, 48, QImage::Format_RGB888);
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x) {
                const int v = (x < 10 && y < 10) ? (i % 2 ? 250 : 5) : 60 + 2 * x;   // the marker, then a ramp
                img.setPixel(x, y, qRgb(v, v, v));
            }
        ASSERT_TRUE(img.save(QString::fromStdString((dir / QStringLiteral("f%1.png").arg(i, 3, 10, QChar('0')).toStdString()).string())));
    }
    app::MainWindow w(false);
    auto m = fake_models(w, "steady");
    m->pump->store(true);
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.set_use_model(true);
    w.set_playback_realtime(false);
    EXPECT_TRUE(w.steady_shots());
    EXPECT_TRUE(w.action("steady-shots")->isChecked());
    w.open_source(QString::fromStdString(dir.string()), true);
    ASSERT_EQ(w.frame_count(), 12u);
    ASSERT_TRUE(wait_for([&] { return w.frame_scalars() != nullptr; }));
    auto play = [&] {
        std::map<int, float> shown;   // frame -> the weight it was shown with
        w.run("first");
        EXPECT_TRUE(wait_for([&] { return w.current_index() == 0 && w.frame_scalars(); }));
        w.run("play");
        EXPECT_TRUE(wait_for([&] {
            if (w.frame_scalars()) shown[int(w.current_index())] = w.frame_scalars()->shadow_weight;
            return w.playback_stats().shown >= 8;
        }, 15000));
        w.run("play");   // stop
        return shown;
    };
    const std::map<int, float> held = play();
    int between = 0;
    for (const auto& [i, v] : held)
        if (i > 1 && v > 0.3f && v < 0.95f) ++between;
    EXPECT_GE(between, 3) << "held weights while playing";
    // Stopped: the frame on screen with its own weight.
    ASSERT_TRUE(wait_for([&] {
        const float v = w.frame_scalars()->shadow_weight;
        return v == 1.0f || v == 0.25f;
    }));
    // Off: each frame plays with its own, and the setting is kept.
    w.run("steady-shots");
    EXPECT_FALSE(w.steady_shots());
    EXPECT_FALSE(QSettings().value("video/steady").toBool());
    const std::map<int, float> own = play();
    for (const auto& [i, v] : own) EXPECT_TRUE(v == 1.0f || v == 0.25f) << i << ": " << v;
}
#endif

#ifdef _WIN32
// 6 Dec 2026: a crash in the tests prints where it happened (function, file and line from the PDB), before GoogleTest
// reports it as an SEH exception with no stack.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>
#include <atomic>
#include <cstdio>
#include <cstring>
namespace {
LONG WINAPI rudra_crash_trace(EXCEPTION_POINTERS* ep) {
    static std::atomic<int> shown{0};
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_ILLEGAL_INSTRUCTION)
        return EXCEPTION_CONTINUE_SEARCH;
    if (shown.fetch_add(1) >= 3) return EXCEPTION_CONTINUE_SEARCH;
    HANDLE proc = GetCurrentProcess(), thread = GetCurrentThread();
    static bool sym = false;
    if (!sym) {
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        sym = SymInitialize(proc, nullptr, TRUE) != FALSE;
    }
    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 f{};
    f.AddrPC.Offset = ctx.Rip;
    f.AddrPC.Mode = AddrModeFlat;
    f.AddrFrame.Offset = ctx.Rbp;
    f.AddrFrame.Mode = AddrModeFlat;
    f.AddrStack.Offset = ctx.Rsp;
    f.AddrStack.Mode = AddrModeFlat;
    const void* at = code == EXCEPTION_ACCESS_VIOLATION ? reinterpret_cast<void*>(ep->ExceptionRecord->ExceptionInformation[1]) : nullptr;
    std::fprintf(stderr, "\n== CRASH 0x%08lX at %p (address %p), test %s\n", code, ep->ExceptionRecord->ExceptionAddress, at,
                 ::testing::UnitTest::GetInstance()->current_test_info()
                     ? ::testing::UnitTest::GetInstance()->current_test_info()->name() : "-");
    for (int i = 0; i < 40 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &f, &ctx, nullptr, SymFunctionTableAccess64,
                                          SymGetModuleBase64, nullptr); ++i) {
        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 512] = {};
        auto* s = reinterpret_cast<SYMBOL_INFO*>(buf);
        s->SizeOfStruct = sizeof(SYMBOL_INFO);
        s->MaxNameLen = 511;
        DWORD64 disp = 0;
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof line;
        DWORD ld = 0;
        const bool hs = SymFromAddr(proc, f.AddrPC.Offset, &disp, s) != FALSE;
        const bool hl = SymGetLineFromAddr64(proc, f.AddrPC.Offset, &ld, &line) != FALSE;
        char mod[MAX_PATH] = "?";
        HMODULE hm = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(f.AddrPC.Offset), &hm))
            GetModuleFileNameA(hm, mod, MAX_PATH);
        const char* m = std::strrchr(mod, '\\') ? std::strrchr(mod, '\\') + 1 : mod;
        std::fprintf(stderr, "  #%02d %s!%s +0x%llx  %s:%lu\n", i, m, hs ? s->Name : "?", static_cast<unsigned long long>(disp),
                     hl ? line.FileName : "", hl ? line.LineNumber : 0UL);
    }
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}
}  // namespace
#endif

namespace {
int g_modal_grace_s = 60;
QPointer<QWidget> g_modal_seen;
QElapsedTimer g_modal_since;

void watch_modal() {
    QWidget* modal = QApplication::activeModalWidget();
    if (modal != g_modal_seen) {
        g_modal_seen = modal;
        g_modal_since.start();
        return;
    }
    if (!modal || g_modal_since.elapsed() < qint64(g_modal_grace_s) * 1000) return;
    QString text = modal->windowTitle();
    if (auto* box = qobject_cast<QMessageBox*>(modal)) text += QStringLiteral(": ") + box->text();
    ADD_FAILURE() << "a modal " << modal->metaObject()->className() << " was left open " << g_modal_grace_s
                  << " s with no answer and was closed by the test watchdog: " << text.toStdString();
    g_modal_seen = nullptr;
    if (auto* dialog = qobject_cast<QDialog*>(modal)) dialog->reject();
    else modal->close();
}
}  // namespace

TEST(Startup, NumbersStayInTheCLocaleUnderACommaLocale) {
    const std::string was = std::setlocale(LC_ALL, nullptr);
    const char* comma = nullptr;
    for (const char* name : {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "German_Germany.1252", "de-DE"})
        if (std::setlocale(LC_ALL, name) && std::localeconv()->decimal_point[0] == ',') { comma = name; break; }
    if (!comma) {
        std::setlocale(LC_ALL, was.c_str());
        GTEST_SKIP() << "no comma-decimal locale on this system";
    }
    app::keep_c_numbers();
    EXPECT_EQ(std::strtod("23.976", nullptr), 23.976) << comma;
    EXPECT_EQ(std::to_string(0.5), "0.500000") << comma;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", 1.25);
    EXPECT_STREQ(buf, "1.250") << comma;
    std::setlocale(LC_ALL, was.c_str());
}

TEST(TestHarness, AModalLeftOpenFailsTheTestAndIsClosed) {
    const int was = g_modal_grace_s;
    g_modal_grace_s = 1;
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, [] { watch_modal(); });
    watch.start(100);
    QElapsedTimer clock;
    clock.start();
    EXPECT_NONFATAL_FAILURE(QMessageBox::information(nullptr, "RUDRA", "nobody answers this"), "nobody answers this");
    EXPECT_LT(clock.elapsed(), 10000);
    EXPECT_EQ(QApplication::activeModalWidget(), nullptr);
    g_modal_grace_s = was;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    AddVectoredExceptionHandler(1, rudra_crash_trace);
#endif
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
#ifdef _WIN32
    // Windows cannot execute the Python shebangs used by the test engines.
    // Only this test binary forwards their standard streams to Python.
    const auto args = app.arguments();
    if (args.size() > 2 && args[1] == "aces-v2-serve" && qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) {
        const auto script = QFileInfo(args[2]).dir().filePath("rudra-native");
        QProcess child;
        child.setProcessChannelMode(QProcess::ForwardedChannels);
        child.setInputChannelMode(QProcess::ForwardedInputChannel);
        child.start(qEnvironmentVariable("RUDRA_TEST_PYTHON"), QStringList{script} + args.mid(1));
        if (!child.waitForFinished(180000) || child.exitStatus() != QProcess::NormalExit) return 1;
        return child.exitCode();
    }
#endif
    app::keep_c_numbers();   // as main.cpp does
    // Settings of their own, never the user's.
    QCoreApplication::setOrganizationName("FXTD Studios (tests)");
    QCoreApplication::setApplicationName("rudra_app_tests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       QString::fromStdString((std::filesystem::temp_directory_path() /
                                                 ("rudra-app-tests-settings-" + std::to_string(QCoreApplication::applicationPid())))
                                                    .string()));
    app::ThemeReport theme = app::apply_theme(app);
    g_theme = &theme;
    // 24 Nov 2026: the AI fill starts on where the computer can run it. The tests run as on one that cannot, so a
    // machine with a 16 GB GPU and the fill installed tests as any other (AppFillView.TheAiFillStartsOn... has both).
    app::set_aifill_here_for_tests(false);
    // 1.5: Clean skies' compression check on opening runs ffmpeg and may swap the shot for a cleaned copy; off in the
    // tests but the one that checks it (CleanCompression.CleanSkiesChecksACompressedShotOnceAsItOpens).
    app::set_auto_clean_for_tests(false);
    app::set_dead_watch_default_for_tests(false);   // 1.5 final: no background dead pixel finder unless a test asks
    // 1.5: the playback disk cache in a folder of this run's own, never the user's (and never a frame from a run before).
    const auto frames_dir = std::filesystem::temp_directory_path() /
                            ("rudra-app-tests-frames-" + std::to_string(QCoreApplication::applicationPid()));
    qputenv("RUDRA_FRAME_CACHE", QByteArray::fromStdString(frames_dir.string()));
    ::testing::InitGoogleTest(&argc, argv);
    // RC1 (19 Dec 2026): a modal dialog that no test answers blocked the whole offscreen run until the CI job's
    // 6-hour limit. One left open g_modal_grace_s seconds is now a failure of the running test, with its text, and
    // is rejected so the run goes on. Tests that answer a dialog do so within milliseconds.
    QTimer modal_watch;
    QObject::connect(&modal_watch, &QTimer::timeout, [] { watch_modal(); });
    modal_watch.start(250);
    return RUN_ALL_TESTS();
}

// 16 Oct 2026: "in export HDR10, HLG and ProRes are not enabled" for a folder
// of frames. They are now: the frames are mastered as a linear EXR sequence
// beside the movie, then encoded as `rudra-native deliver` encodes them.
#ifdef RUDRA_HAVE_STILL_DECODE
TEST(AppVideo, AFolderOfFramesExportsToAMovie) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    const auto dir = fresh_dir("folder-movie-frames");
    std::filesystem::create_directories(dir);
    for (int i = 0; i < 4; ++i) {
        QImage img(64, 48, QImage::Format_RGB888);
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x) img.setPixel(x, y, qRgb(20 + 3 * x, 40 + 2 * y, 30 + 10 * i));
        ASSERT_TRUE(img.save(QString::fromStdString((dir / QStringLiteral("f%1.png").arg(i, 3, 10, QChar('0')).toStdString()).string())));
    }
    app::MainWindow w(false);
    const auto out = fresh_dir("folder-movie-out");
    std::filesystem::create_directories(out);
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(out.string()));
    w.findChild<QLineEdit*>("renderName")->setText("sh020");
    w.open_source(QString::fromStdString(dir.string()), true);
    ASSERT_EQ(w.frame_count(), 4u);
    ASSERT_TRUE(w.shot_is_frame_folder());
    EXPECT_FALSE(w.shot_is_video());
    w.open_export_sheet();
    auto* sheet = static_cast<app::ExportSheet*>(w.findChild<QDialog*>("exportSheet"));
    ASSERT_NE(sheet, nullptr);
    for (const char* id : {"hdr10", "hlg", "prores", "prores4444"}) EXPECT_TRUE(sheet->findChild<QWidget*>(id)->isEnabled()) << id;
    sheet->pick("prores");
    EXPECT_EQ(sheet->video_format(), "prores422hq");
    EXPECT_FALSE(sheet->findChild<QWidget*>("exportEncodingRow")->isVisibleTo(sheet));   // PQ only from frames
    EXPECT_TRUE(sheet->findChild<QWidget*>("exportFpsRow")->isVisibleTo(sheet));
    sheet->pick("hdr10");
    EXPECT_EQ(text_of(*sheet, "exportFrames"), "All 4, mastered as EXR, then as a movie (no audio)");
    EXPECT_TRUE(text_of(*sheet, "exportDest").endsWith("sh020_hdr10.mp4")) << text_of(*sheet, "exportDest").toStdString();
    auto* fps = sheet->findChild<QComboBox*>("exportFps");
    fps->setCurrentIndex(fps->findText("25"));
    EXPECT_DOUBLE_EQ(sheet->fps(), 25.0);
    sheet->export_now();
    ASSERT_TRUE(wait_for([&] { return !w.mastering() && !w.encoding_movie() &&
                                      std::filesystem::exists(out / "sh020_hdr10.mp4"); }, 60000))
        << status_of(w).toStdString();
    EXPECT_TRUE(status_of(w).startsWith("Movie written")) << status_of(w).toStdString();
    int exrs = 0;
    for (const auto& e : std::filesystem::directory_iterator(out / "sh020_hdr10_frames")) exrs += e.path().extension() == ".exr";
    EXPECT_EQ(exrs, 4);
    const auto movie = rudra::probe_video(out / "sh020_hdr10.mp4");
    ASSERT_TRUE(movie) << movie.error().message;
    ASSERT_EQ(movie->video_streams.size(), 1u);
    const auto& stream = movie->video_streams.front();
    EXPECT_EQ(stream.avg_frame_rate, "25/1");
    EXPECT_EQ(stream.color_primaries, "bt2020");
    EXPECT_EQ(stream.color_transfer, "smpte2084");
    EXPECT_EQ(stream.color_space, "bt2020nc");
    EXPECT_EQ(movie->frames.size(), 4u);
    // Nothing is replaced: a second export under the same name is refused.
    EXPECT_FALSE(w.export_frames_to_movie("hdr10", 25.0));
    EXPECT_TRUE(status_of(w).contains("already there")) << status_of(w).toStdString();
    // Exercise every remaining folder-delivery format, not only enabled tiles.
    for (const auto& format : {"hlg", "ffv1rgb16", "rgb16mov", "prores422hq", "prores4444"}) {
        SCOPED_TRACE(format);
        w.findChild<QLineEdit*>("renderName")->setText(format);
        ASSERT_TRUE(w.export_frames_to_movie(format, 24.0)) << status_of(w).toStdString();
        const auto output = out / (std::string(format) + "_" + format +
                                  (std::string(format) == "ffv1rgb16" ? ".mkv" : std::string(format) == "hlg" ? ".mp4" : ".mov"));
        ASSERT_TRUE(wait_for([&] { return !w.mastering() && !w.encoding_movie() && std::filesystem::exists(output); }, 60000))
            << status_of(w).toStdString();
        ASSERT_TRUE(std::filesystem::exists(output)) << status_of(w).toStdString();
        auto probe = rudra::probe_video(output);
        ASSERT_TRUE(probe) << probe.error().message;
        ASSERT_EQ(probe->video_streams.size(), 1u);
        EXPECT_EQ(probe->frames.size(), 4u);
        EXPECT_EQ(probe->video_streams.front().avg_frame_rate, "24/1");
        EXPECT_EQ(probe->video_streams.front().codec_name, std::string(format) == "ffv1rgb16" ? "ffv1"
                                                           : std::string(format) == "hlg"      ? "hevc"
                                                           : std::string(format) == "rgb16mov" ? "rawvideo"
                                                                                               : "prores");
    }
    // A single still is EXR only.
    w.add_files({decode_dir() / "png8_rgb.png"});
    EXPECT_FALSE(w.shot_is_frame_folder());
    w.open_export_sheet();
    EXPECT_FALSE(sheet->findChild<QWidget*>("hdr10")->isEnabled());
}
#endif

// ---- Headroom preview in the window (E1, 17 Oct 2026) ------------------------
// The routing, refusal, undo/restore and playback lifecycle, over a fake
// renderer (the real decoder needs Windows source leases; the Windows workflow
// check runs it end to end).
#ifdef RUDRA_HAVE_STILL_DECODE
namespace {
class FakeHeadroomPort final : public rudra::HeadroomPreviewPort {
public:
    struct Shared {
        std::mutex mu;
        int opens = 0, seeks = 0, configures = 0;
        std::optional<rudra::Error> fail_render;
    };
    explicit FakeHeadroomPort(std::shared_ptr<Shared> sh) : sh_(std::move(sh)) {}
    struct Token final : Pending {
        int revision = 0;
        rudra::HeadroomShown shown;
    };
    rudra::Result<void> configure(const rudra::Session& s, bool, bool model, bool steady) override {
        std::lock_guard lock(mu_);
        ++revision_;
        { std::lock_guard l(sh_->mu); ++sh_->configures; }
        ok_ = false;
        if (s.grade.headroom_policy != rudra::HeadroomPolicy::Bt1886V1)
            return rudra::make_error(rudra::ErrorCode::Unsupported, "Headroom preview requires bt1886-headroom-v1");
        if (model || steady)
            return rudra::make_error(rudra::ErrorCode::Unsupported, "Headroom preview requires model and temporal hold off");
        if (s.anchor || s.carry_chroma || s.grade.clip_fill)
            return rudra::make_error(rudra::ErrorCode::Unsupported, "Headroom preview requires anchor, carry chroma and clip fill off");
        ok_ = true;
        exposure_ = s.grade.exposure_ev;
        return {};
    }
    rudra::Result<void> open(const std::filesystem::path&, rudra::FloatFrameRange r) override {
        std::lock_guard lock(mu_);
        if (!ok_) return rudra::make_error(rudra::ErrorCode::Unsupported, "no grade");
        { std::lock_guard l(sh_->mu); ++sh_->opens; }
        set(r);
        return {};
    }
    rudra::Result<void> seek(rudra::FloatFrameRange r) override {
        std::lock_guard lock(mu_);
        { std::lock_guard l(sh_->mu); ++sh_->seeks; }
        set(r);
        return {};
    }
    rudra::Result<std::shared_ptr<Pending>> render_next(std::chrono::milliseconds wait) override {
        std::unique_lock lock(mu_);
        if (!ok_) return rudra::make_error(rudra::ErrorCode::Unsupported, "no grade");
        {
            std::lock_guard l(sh_->mu);
            if (sh_->fail_render) {
                auto e = *sh_->fail_render;
                sh_->fail_render.reset();
                return e;
            }
        }
        if (next_ < 0) {
            cv_.wait_for(lock, wait);
            return rudra::make_error(rudra::ErrorCode::Busy, "nothing yet");
        }
        if (next_ >= end_) return rudra::make_error(rudra::ErrorCode::NotFound, "range done");
        auto t = std::make_shared<Token>();
        t->index = next_++;
        t->revision = revision_;
        auto img = std::make_shared<rudra::NetworkLinearImage>(2, 3, float(0.02 * std::exp2(exposure_)));
        t->shown.index = t->index;
        t->shown.width = 3;
        t->shown.height = 2;
        t->shown.model = img;
        t->shown.baseline = img;
        t->shown.rendered_bytes = 2 * 2 * 3 * 3 * sizeof(float);
        t->rendered_bytes = t->shown.rendered_bytes;
        lock.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        return std::shared_ptr<Pending>(t);
    }
    rudra::Result<void> present(const Pending& p, const std::function<void(const rudra::HeadroomShown&)>& d) override {
        std::lock_guard lock(mu_);
        const auto& t = static_cast<const Token&>(p);
        if (t.revision != revision_) return rudra::make_error(rudra::ErrorCode::Cancelled, "stale");
        d(t.shown);
        return {};
    }
    void cancel() override {
        std::lock_guard lock(mu_);
        ++revision_;
        next_ = -1;
        cv_.notify_all();
    }

private:
    void set(rudra::FloatFrameRange r) {
        ++revision_;
        next_ = r.first;
        end_ = r.first + r.count;
        cv_.notify_all();
    }
    std::shared_ptr<Shared> sh_;
    std::mutex mu_;
    std::condition_variable cv_;
    int revision_ = 0, next_ = -1, end_ = -1;
    bool ok_ = false;
    double exposure_ = 0.0;
};

std::shared_ptr<FakeHeadroomPort::Shared> fake_headroom(app::MainWindow& w) {
    auto sh = std::make_shared<FakeHeadroomPort::Shared>();
    w.set_headroom_port_factory([sh]() -> rudra::Result<std::unique_ptr<rudra::HeadroomPreviewPort>> {
        return std::unique_ptr<rudra::HeadroomPreviewPort>(new FakeHeadroomPort(sh));
    });
    return sh;
}

std::filesystem::path headroom_clip() {
    return std::filesystem::path(RUDRA_GOLDEN_DIR) / "video" / "clips" / "bars_709.mp4";
}

// The controls the v1 preview refuses, turned off as an artist would.
void headroom_ready_controls(app::MainWindow& w) {
    w.set_steady_shots(false);
    if (w.session().anchor) w.session().toggle_anchor();
    if (w.session().carry_chroma) w.session().toggle_carry_chroma();
    if (w.session().grade.clip_fill) w.session().toggle_clip_fill();
    w.session().set_source("bt1886");   // headroom v1 is BT.1886 only; a new session starts on the shoulder (1.3.3)
}
}  // namespace

TEST(AppHeadroom, ClosedUnlessTheWindowIsCapable) {
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_FALSE(w.headroom_capable());
    EXPECT_FALSE(w.set_headroom_preview(true));
    EXPECT_EQ(w.session().grade.headroom_policy, HeadroomPolicy::Disabled);
    EXPECT_FALSE(w.headroom_routed());
}

TEST(AppSuperWhites, TheMenuSaysWhyWithoutAMovie) {
    QSettings().clear();
    app::MainWindow w(false);
    w.run("keep-super-whites");
    EXPECT_FALSE(w.headroom_capable());
    EXPECT_EQ(w.session().grade.headroom_policy, HeadroomPolicy::Disabled);
    EXPECT_TRUE(w.problem().contains("Open a movie first")) << w.problem().toStdString();
    EXPECT_FALSE(w.action("keep-super-whites")->isChecked());
    EXPECT_FALSE(QSettings().value("experimental/superWhites", false).toBool());
}

TEST(AppSuperWhites, TheMenuOpensSupportTurnsOffWhatV1RefusesAndRoutes) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false);   // a window started without the choice
    auto sh = fake_headroom(w);
    w.open_source(QString::fromStdString(headroom_clip().string()));
    ASSERT_GE(w.frame_count(), 3u);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    // 1.5 (2 Dec 2026): another Source is set to BT.1886, which the policy reads (before 1.5 it was refused).
    w.session().set_source("aces");
    ASSERT_TRUE(w.session().grade.clip_fill);   // the default: turned off by the menu
    w.run("keep-super-whites");
    EXPECT_EQ(w.session().grade.source, "bt1886");
    EXPECT_TRUE(w.headroom_capable());
    EXPECT_TRUE(QSettings().value("experimental/superWhites", false).toBool());
    EXPECT_EQ(w.session().grade.headroom_policy, HeadroomPolicy::Bt1886V1);
    EXPECT_FALSE(w.session().grade.clip_fill);
    EXPECT_FALSE(w.session().anchor);
    EXPECT_FALSE(w.session().carry_chroma);
    EXPECT_TRUE(w.action("keep-super-whites")->isChecked());
    EXPECT_TRUE(w.headroom_routed());
    ASSERT_TRUE(wait_for([&] { return w.headroom_frame() != nullptr; })) << w.headroom_problem().toStdString();
    // 1.5: what it turned off stays off, greyed, and says why when asked for.
    EXPECT_FALSE(w.action("clip-fill")->isEnabled());
    EXPECT_FALSE(w.action("steady-shots")->isEnabled());
    EXPECT_TRUE(w.action("clip-fill")->toolTip().contains("Keep super-whites")) << w.action("clip-fill")->toolTip().toStdString();
    w.run("clip-fill");   // greyed: nothing happens
    EXPECT_FALSE(w.session().grade.clip_fill);
    EXPECT_EQ(w.session().grade.headroom_policy, HeadroomPolicy::Bt1886V1);
    // Off again: the usual reading, and the support stays for this window.
    w.run("keep-super-whites");
    EXPECT_EQ(w.session().grade.headroom_policy, HeadroomPolicy::Disabled);
    EXPECT_FALSE(w.headroom_routed());
    EXPECT_FALSE(w.action("keep-super-whites")->isChecked());
    EXPECT_TRUE(w.headroom_capable());
    EXPECT_TRUE(w.action("clip-fill")->isEnabled());   // back with super-whites off
    EXPECT_TRUE(w.action("steady-shots")->isEnabled());
}

TEST(AppHeadroom, PausedFramesRouteThroughTheDriverAndUndoReturnsToLegacy) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false, true);
    auto sh = fake_headroom(w);
    w.open_source(QString::fromStdString(headroom_clip().string()));
    ASSERT_GE(w.frame_count(), 3u);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    headroom_ready_controls(w);
    ASSERT_TRUE(w.set_headroom_preview(true));
    EXPECT_TRUE(w.headroom_routed());
    ASSERT_TRUE(wait_for([&] { return w.headroom_frame() != nullptr; })) << w.headroom_problem().toStdString();
    EXPECT_EQ(w.headroom_frame()->index, 0);
    EXPECT_EQ(w.presented_index(), 0);
    EXPECT_EQ(w.frame_fields(), nullptr) << "no legacy frame is kept on screen beside the preview";
    // E2: the readouts and scopes are the headroom frame's own (2 x 3 at 0.02 = 200 nits).
    ASSERT_TRUE(wait_for([&] { return w.measurement() != nullptr; }));
    EXPECT_EQ(w.measurement()->width, 3);
    EXPECT_NEAR(w.measurement()->measured.metrics.peak_nits, 200.0, 0.5);
    EXPECT_TRUE(w.measurement()->sdr8.empty()) << "nothing borrowed from the legacy path";
    // Stepping seeks the same prepared source.
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 1; }));
    { std::lock_guard l(sh->mu); EXPECT_EQ(sh->opens, 1); EXPECT_GE(sh->seeks, 1); }
    // A grade change renders the paused frame again with the new grade.
    const auto before = w.headroom_stats().presented;
    w.session().nudge_exposure(1);
    ASSERT_TRUE(wait_for([&] { return w.headroom_stats().presented > before; }));
    EXPECT_EQ(w.presented_index(), 1);
    EXPECT_NEAR(w.headroom_frame()->model->buffer().at(0, 0, 0), 0.04f, 1e-6f);
    // Undo the exposure, then the policy: the legacy engine shows the frame again.
    w.run("undo");
    ASSERT_TRUE(wait_for([&] { return w.headroom_frame() && w.headroom_frame()->model->buffer().at(0, 0, 0) < 0.03f; }));
    w.run("undo");
    EXPECT_EQ(w.session().grade.headroom_policy, HeadroomPolicy::Disabled);
    EXPECT_FALSE(w.headroom_routed());
    EXPECT_EQ(w.headroom_frame(), nullptr);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr && w.presented_index() == 1; }));
    // Redo: back to the preview, on the same frame.
    w.run("redo");
    ASSERT_TRUE(wait_for([&] { return w.headroom_frame() != nullptr && w.presented_index() == 1; }));
    EXPECT_EQ(w.frame_fields(), nullptr);
}

TEST(AppHeadroom, ARefusedGradeShowsWhyAndNoLegacyPicture) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false, true);
    fake_headroom(w);
    w.open_source(QString::fromStdString(headroom_clip().string()));
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    // Steady shots, anchor, chroma and the clip fill are on by default: refused,
    // and nothing is changed to make it pass.
    ASSERT_TRUE(w.set_headroom_preview(true));
    ASSERT_TRUE(wait_for([&] { return !w.headroom_problem().isEmpty(); }));
    EXPECT_TRUE(w.headroom_problem().contains("temporal hold")) << w.headroom_problem().toStdString();
    EXPECT_TRUE(w.steady_shots());
    EXPECT_TRUE(w.session().anchor);
    EXPECT_EQ(w.headroom_frame(), nullptr);
    EXPECT_EQ(w.frame_fields(), nullptr);
    EXPECT_EQ(w.presented_index(), -1);
    QTest::qWait(100);   // a late legacy frame must not land either
    EXPECT_EQ(w.frame_fields(), nullptr);
    // Fixing the controls brings the preview without another request.
    headroom_ready_controls(w);
    ASSERT_TRUE(wait_for([&] { return w.headroom_frame() != nullptr; })) << w.headroom_problem().toStdString();
    EXPECT_TRUE(w.headroom_problem().isEmpty());
}

TEST(AppHeadroom, PlaysThroughTheDriverAndStopsOnTheFrameReached) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false, true);
    fake_headroom(w);
    w.open_source(QString::fromStdString(headroom_clip().string()));
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    headroom_ready_controls(w);
    ASSERT_TRUE(w.set_headroom_preview(true));
    ASSERT_TRUE(wait_for([&] { return w.headroom_frame() != nullptr; }));
    w.run("play");
    EXPECT_TRUE(w.playing());
    ASSERT_TRUE(wait_for([&] { return w.presented_index() >= 2; }));
    w.run("play");   // stop
    EXPECT_FALSE(w.playing());
    const int at = w.current_index();
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == at && !w.headroom_stats().active; }));
    QTest::qWait(60);
    EXPECT_EQ(w.presented_index(), at) << "no frame of the stopped range lands afterwards";
    // To the end: playback stops by itself.
    w.run("play");
    ASSERT_TRUE(wait_for([&] { return !w.playing(); }, 15000));
    EXPECT_EQ(w.presented_index(), int(w.frame_count()) - 1);
    EXPECT_TRUE(log_tail(w).contains("end of the shot")) << log_tail(w).toStdString();
}

TEST(AppHeadroom, AFailureIsReportedWithoutFallingBack) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false, true);
    auto sh = fake_headroom(w);
    w.open_source(QString::fromStdString(headroom_clip().string()));
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    headroom_ready_controls(w);
    {
        std::lock_guard l(sh->mu);
        sh->fail_render = rudra::make_error(rudra::ErrorCode::IntegrityError, "The source changed while previewing");
    }
    ASSERT_TRUE(w.set_headroom_preview(true));
    ASSERT_TRUE(wait_for([&] { return !w.headroom_problem().isEmpty(); }));
    EXPECT_TRUE(w.headroom_problem().contains("source changed"));
    EXPECT_EQ(w.headroom_frame(), nullptr);
    EXPECT_EQ(w.frame_fields(), nullptr);
    // A new request (another frame) tries again.
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 1; }));
    EXPECT_TRUE(w.headroom_problem().isEmpty());
}

TEST(AppHeadroom, MovieExportsRunTheTransactionalHeadroomPath) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    const auto out = fresh_dir("headroom-export");
    std::filesystem::create_directories(out);
    // The real float decoder accepts YUV444; the generic playback fixture is
    // YUV420 and only worked with the fake preview port, not a real export.
    const auto source444 = out.parent_path() / (out.filename().string() + "-source444.mkv");
    auto prepared444 = rudra::run_tool({"ffmpeg", "-v", "error", "-y", "-i", headroom_clip().string(),
        "-c:v", "ffv1", "-pix_fmt", "yuv444p10le", "-color_range", "tv", "-colorspace", "bt709",
        "-color_primaries", "bt709", "-color_trc", "bt709", source444.string()});
    ASSERT_TRUE(prepared444) << prepared444.error().message;
    app::MainWindow w(false, true);
    fake_headroom(w);
    w.open_source(QString::fromStdString(source444.string()));
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    headroom_ready_controls(w);
    ASSERT_TRUE(w.set_headroom_preview(true));
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString(out.string()));
    w.findChild<QLineEdit*>("renderName")->setText("graded");
    // Log masters are not supported: refused, nothing written (the EXR below takes any log in the grading app).
    EXPECT_FALSE(w.queue_video_export("prores4444_logc4"));
    EXPECT_TRUE(log_tail(w).contains("does not support the headroom policy")) << log_tail(w).toStdString();
    // 1.5: Master EXR writes the frame on screen through the headroom path (float linear Rec.2020, 1.0 = 203 nits),
    // never the legacy master.
    w.master();
    EXPECT_FALSE(w.mastering());
    EXPECT_TRUE(w.exporting_headroom());
    ASSERT_TRUE(wait_for([&] { return !w.exporting_headroom(); }, 60000));
#ifdef _WIN32
    {
        int exrs = 0;
        for (const auto& e : std::filesystem::directory_iterator(out / "graded")) exrs += e.path().extension() == ".exr";
        EXPECT_EQ(exrs, 1) << w.headroom_export_result().toStdString();
        EXPECT_TRUE(std::filesystem::exists(out / "graded" / "graded.json"));
    }
#endif
    // HDR10 runs the headroom export, never the legacy queue.
    ASSERT_TRUE(w.queue_video_export("hdr10"));
    EXPECT_TRUE(w.exporting_headroom());
    EXPECT_FALSE(w.video_queues().running());
    ASSERT_TRUE(wait_for([&] { return !w.exporting_headroom(); }, 60000));
#ifdef _WIN32
    EXPECT_TRUE(std::filesystem::exists(out / "graded.mp4")) << w.headroom_export_result().toStdString();
    EXPECT_TRUE(std::filesystem::exists(out / "graded.mp4.json"));
    w.findChild<QLineEdit*>("renderName")->setText("graded16");
    ASSERT_TRUE(w.queue_video_export("ffv1rgb16"));
    ASSERT_TRUE(wait_for([&] { return !w.exporting_headroom(); }, 60000));
    ASSERT_TRUE(std::filesystem::exists(out / "graded16.mkv")) << w.headroom_export_result().toStdString();
    EXPECT_TRUE(std::filesystem::exists(out / "graded16.mkv.json"));
    auto rgb16 = rudra::probe_video(out / "graded16.mkv");
    ASSERT_TRUE(rgb16);
    ASSERT_EQ(rgb16->video_streams.size(), 1u);
    EXPECT_EQ(rgb16->video_streams.front().pix_fmt, "gbrp16le");
    EXPECT_EQ(rgb16->video_streams.front().color_space, "gbr");
#else
    // Source leases are Windows-only: refused at preparation, nothing published or staged.
    EXPECT_TRUE(log_tail(w).contains("did not publish anything")) << log_tail(w).toStdString();
    EXPECT_TRUE(std::filesystem::is_empty(out));
#endif
}

TEST(AppHeadroom, AProjectRestoresThePreviewOnlyInACapableWindow) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    const auto dir = fresh_dir("headroom-project");
    {
        app::MainWindow w(false, true);
        fake_headroom(w);
        w.open_source(QString::fromStdString(headroom_clip().string()));
        ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
        headroom_ready_controls(w);
        ASSERT_TRUE(w.set_headroom_preview(true));
        w.run("next");
        w.run("next");
        ASSERT_TRUE(wait_for([&] { return w.presented_index() == 2; }));
        ASSERT_TRUE(w.save_project_to(dir / "hr.rudra")) << log_tail(w).toStdString();
    }
    {
        app::MainWindow w(false, true);
        fake_headroom(w);
        w.set_steady_shots(false);   // a window setting, not in the project
        ASSERT_TRUE(w.open_project(dir / "hr.rudra")) << log_tail(w).toStdString();
        EXPECT_EQ(w.session().grade.headroom_policy, HeadroomPolicy::Bt1886V1);
        ASSERT_TRUE(wait_for([&] { return w.presented_index() == 2 && w.headroom_frame(); }))
            << w.headroom_problem().toStdString();
        EXPECT_EQ(w.frame_fields(), nullptr);
        w.run("close");
        EXPECT_FALSE(w.headroom_routed());
        EXPECT_EQ(w.headroom_frame(), nullptr);
        EXPECT_FALSE(w.headroom_stats().active);
    }
    {
        app::MainWindow w(false);   // the default window still refuses it
        EXPECT_FALSE(w.open_project(dir / "hr.rudra"));
    }
}
TEST(AppHeadroom, ReplacingTheShotReopensOrLeavesTheRoute) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    app::MainWindow w(false, true);
    auto sh = fake_headroom(w);
    w.open_source(QString::fromStdString(headroom_clip().string()));
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    headroom_ready_controls(w);
    ASSERT_TRUE(w.set_headroom_preview(true));
    ASSERT_TRUE(wait_for([&] { return w.headroom_frame() != nullptr; }));
    // A folder of stills is not a movie: the legacy engine takes it, the policy stays in the grade.
    w.open_source(QString::fromStdString(decode_dir().string()), true);
    EXPECT_FALSE(w.headroom_routed());
    EXPECT_EQ(w.headroom_frame(), nullptr);
    ASSERT_TRUE(wait_for([&] { return w.frame_fields() != nullptr; }));
    EXPECT_FALSE(w.headroom_stats().active);
    // A movie again: a fresh driver opens it.
    w.open_source(QString::fromStdString(headroom_clip().string()));
    ASSERT_TRUE(wait_for([&] { return w.headroom_frame() != nullptr; })) << w.headroom_problem().toStdString();
    EXPECT_EQ(w.frame_fields(), nullptr);
    std::lock_guard l(sh->mu);
    EXPECT_EQ(sh->opens, 2);
}
#endif


// ---- Deliver > Learned ACES 2.0 master… (aces_master.hpp, 26 Oct 2026) ------
#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QProgressBar>
#include <QPushButton>
#include "aces_master.hpp"
#include "batch_queue.hpp"
#include "batch_page.hpp"
#include <QAction>
#include <QCheckBox>
#include <QStackedWidget>
#include "edl.hpp"
#include <QJsonArray>
#include "aces_engine.hpp"
#include <QJsonObject>

namespace {

std::filesystem::path stand_in_program(const std::filesystem::path& script) {
#ifdef _WIN32
    (void)script;
    return QCoreApplication::applicationFilePath().toStdU16String();
#else
    return script;
#endif
}

std::filesystem::path aces_tmp(const std::string& name) {
    const auto d = std::filesystem::temp_directory_path() / ("rudra-app-aces-" + name);
    std::filesystem::remove_all(d);
    std::filesystem::create_directories(d);
    return d;
}

void write_text(const std::filesystem::path& p, const std::string& s) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p) << s;
}

json aces_manifest(bool parity, bool guard) {
    return json{{"contract", "rudra_native_aces_v2_staged"}, {"contract_major", 2},
                {"model_contract", {{"id", "aces2_test"}, {"full_context", "independent_pixel_rms"}, {"ocio_version", "2.5.2"},
                                    {"config", "cg-config-v4.0.0_aces-v2.0_ocio-v2.5"}, {"view", "ACES 2.0 - SDR 100 nits (Rec.709)"},
                                    {"display", "Rec.1886 Rec.709 - Display"}}},
                {"checkpoint_sha256", "f73f14c7e74d5bb54d0cbf949b94365f"}, {"g1_sha256", "dd10d83287efa1ab"}, {"g1_file", "rudra_g1.ts"},
                {"onnx_file", nullptr},
                {"clipped_smoothing", {{"name", "hybrid64"}, {"sigma", 64.0}, {"ramp", 1.0}, {"start", 0.0}, {"mode", "hybrid"}}},
                {"appearance_constraint", {{"max_display_error_codes", 1}, {"include_fully_clipped", true}, {"forbid_new_negative_y", guard}}},
                {"parity_pass", parity}, {"release_authorized", false}};
}

// A package that runs on every target: macOS's are all ONNX Runtime, and the dialog refuses a
// package without an ONNX model there (the 1.1.0 release build's three macOS failures, 6 Nov 2026).
json aces_manifest_any_target() {
    json m = aces_manifest(true, true);
    m["onnx_file"] = "rudra_g1.onnx";
    m["onnx_sha256"] = "880e7b698a099b8d";
    m["onnx_tolerance"] = json{{"limit_display_codes", 0.25}};   // read with the file (core/aces_v2_manifest.cpp)
    return m;
}

}  // namespace

TEST(AcesMaster, ParsesTheCommandsProgressLines) {
    auto p = app::parse_aces_progress("frame 001.png -> frame 001.exr  361 ms  remaining_display_errors=0");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->source, "frame 001.png");
    EXPECT_EQ(p->exr, "frame 001.exr");
    EXPECT_DOUBLE_EQ(p->milliseconds, 361.0);
    EXPECT_EQ(p->remaining_display_errors, 0u);
    p = app::parse_aces_progress("a.tif -> a.exr  12.5 ms  remaining_display_errors=7\r");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->remaining_display_errors, 7u);
    EXPECT_FALSE(app::parse_aces_progress("error [NotFound]: No stills found."));
    EXPECT_FALSE(app::parse_aces_progress(""));
}

TEST(AcesMaster, CollectsStillsAndRefusesSameNameExrs) {
    const auto d = aces_tmp("stills");
    for (const char* f : {"b.png", "a.jpg", "notes.txt", "c.TIF"}) write_text(d / f, "x");
    const auto stills = app::collect_aces_stills(d);
    ASSERT_EQ(stills.size(), 3u);
    EXPECT_EQ(stills[0].filename(), "a.jpg");
    EXPECT_FALSE(app::aces_name_collision(stills));
    write_text(d / "A.png", "x");   // a.jpg and A.png both want a.exr
    EXPECT_TRUE(app::aces_name_collision(app::collect_aces_stills(d)));
    EXPECT_EQ(app::collect_aces_stills(d / "b.png").size(), 1u);
    EXPECT_TRUE(app::collect_aces_stills(d / "notes.txt").empty());
    EXPECT_TRUE(app::collect_aces_stills(d / "missing").empty());
}

TEST(AcesMaster, CollectsAVideoAsItsOwnInput) {
    const auto d = aces_tmp("video_inputs");
    for (const char* f : {"a.png", "clip.MP4", "take.mov"}) write_text(d / f, "x");
    EXPECT_TRUE(app::is_aces_video(d / "clip.MP4"));
    EXPECT_TRUE(app::is_aces_video(d / "take.mov"));
    EXPECT_FALSE(app::is_aces_video(d / "a.png"));
    // A folder gives its stills only; a video is chosen on its own.
    ASSERT_EQ(app::collect_aces_stills(d).size(), 1u);
    ASSERT_EQ(app::collect_aces_stills(d / "clip.MP4").size(), 1u);
    EXPECT_EQ(app::collect_aces_stills(d / "clip.MP4")[0].filename(), "clip.MP4");
}

TEST(AcesMaster, ReadsAVideoAndOffersItsFramesForPreview) {
    if (QStandardPaths::findExecutable("ffmpeg").isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
        GTEST_SKIP() << "ffmpeg and ffprobe are not on the PATH";
    QSettings().clear();
    const auto root = aces_tmp("video_dialog");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    const auto clip = root / "shot.mp4";
    QProcess ff;
    ff.start("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=size=64x32:rate=24", "-frames:v", "30",
                        "-pix_fmt", "yuv420p", "-c:v", "libx264", QString::fromStdString(clip.string())});
    ASSERT_TRUE(ff.waitForFinished(60000));
    ASSERT_EQ(ff.exitCode(), 0) << ff.readAllStandardError().toStdString();
    app::AcesMasterDialog d(nullptr, {root}, clip);
    const QString note = d.findChild<QLabel*>("acesFramesNote")->text();
    EXPECT_TRUE(note.startsWith("Video: 30 frames, 64 × 32, 24 fps, 8-bit")) << note.toStdString();
    auto* pick = d.findChild<QComboBox*>("acesPreviewFrame");
    ASSERT_EQ(pick->count(), 12);   // spread over the clip, first and last included
    EXPECT_EQ(pick->itemData(0, Qt::UserRole + 1).toInt(), 0);
    EXPECT_EQ(pick->itemData(11, Qt::UserRole + 1).toInt(), 29);
    EXPECT_EQ(pick->itemText(11), "shot.mp4 · frame 29");
    EXPECT_EQ(pick->itemData(5).toString(), QString::fromStdString(clip.string()));
    // An unreadable video says so, and offers nothing to preview or master.
    write_text(root / "broken.mp4", "not a video");
    d.set_input(root / "broken.mp4");
    EXPECT_TRUE(d.findChild<QLabel*>("acesFramesNote")->text().startsWith("This video cannot be read"));
    EXPECT_EQ(pick->count(), 0);
    EXPECT_FALSE(d.ready());
    QSettings().clear();
}

TEST(AcesMaster, FindsOnlyPackagesTheContractAccepts) {
    const auto root = aces_tmp("packages");
    write_text(root / "good" / "manifest.json", aces_manifest(true, true).dump());
    write_text(root / "failed_parity" / "manifest.json", aces_manifest(false, true).dump());
    write_text(root / "v1" / "manifest.json", json{{"contract", "rudra_native_v1"}}.dump());
    std::filesystem::create_directories(root / "empty");
    const auto found = app::find_aces_packages({root, root / "good", root / "missing"});
    ASSERT_EQ(found.size(), 1u);   // the good one, once, though two roots reach it
    EXPECT_EQ(found[0].root.filename(), "good");
    EXPECT_TRUE(found[0].luminance_guard);
    EXPECT_FALSE(found[0].has_onnx);
    EXPECT_FALSE(found[0].release_authorized);
}

TEST(AcesMaster, TheFirstRunNamesAnInstalledAcesModel) {
    // 9 Nov 2026 feedback: with only RUDRA ACES 2 installed the Model step said
    // "No model package found", and the Model packages list called it unreadable.
    QSettings().clear();
    const auto root = aces_tmp("first-run");
    const auto pkg = root / "RUDRA_ACES_2";
    write_text(pkg / "rudra_g1.ts", "the model");
    json m = aces_manifest(true, true);
    m["g1_sha256"] = *sha256_file(pkg / "rudra_g1.ts");
    write_text(pkg / "manifest.json", m.dump());
    {
        app::MainWindow w(false);
        w.add_model_root(root);
        w.rescan_models();
        for (const auto& e : w.catalog().entries) EXPECT_NE(e.package.filename(), "RUDRA_ACES_2");
        app::FirstRun fr(&w, false);
        EXPECT_TRUE(fr.findChild<QLabel*>("frModel")->text().startsWith("Learned ACES 2.0 model"))
            << fr.findChild<QLabel*>("frModel")->text().toStdString();
        EXPECT_TRUE(fr.findChild<QLabel*>("frModelStatus")->text().startsWith("Installed and checked"));
        EXPECT_EQ(fr.findChild<QLabel*>("frDotModel")->property("state").toString(), "done");
    }
    // Found only where the ACES dialog saved it, and damaged: found, not checked.
    QSettings().clear();
    QSettings().setValue("aces/package", QString::fromStdU16String(pkg.u16string()));
    write_text(pkg / "rudra_g1.ts", "changed");
    {
        app::MainWindow w(false);
        app::FirstRun fr(&w, false);
        EXPECT_TRUE(fr.findChild<QLabel*>("frModel")->text().startsWith("Learned ACES 2.0 model"));
        EXPECT_TRUE(fr.findChild<QLabel*>("frModelStatus")->text().startsWith("Found, but its files do not check"))
            << fr.findChild<QLabel*>("frModelStatus")->text().toStdString();
        EXPECT_EQ(fr.findChild<QLabel*>("frDotModel")->property("state").toString(), "fail");
    }
    QSettings().clear();
}

TEST(AcesMaster, CommandArgumentsCarryTheChoices) {
    app::AcesRunSettings s;
    s.package = "pkg";
    s.input = "in";
    s.out = "out";
    s.runtime = "onnxruntime";
    s.device = "directml";
    s.luminance_guard = false;
    const QStringList a = app::aces_cli_arguments(s);
    EXPECT_EQ(a.first(), "aces-v2");
    EXPECT_TRUE(a.contains("--no-luminance-guard"));
    EXPECT_EQ(a.at(a.indexOf("--runtime") + 1), "onnxruntime");
    EXPECT_EQ(a.at(a.indexOf("--device") + 1), "directml");
    s.luminance_guard = true;
    EXPECT_TRUE(app::aces_cli_arguments(s).contains("--luminance-guard"));
#ifdef __APPLE__
    ASSERT_EQ(app::aces_run_targets().size(), 2u);   // ONNX Runtime: the CPU, then Core ML
    EXPECT_EQ(app::aces_run_targets()[0].device, "cpu");
    EXPECT_EQ(app::aces_run_targets()[1].device, "coreml");
#else
    ASSERT_EQ(app::aces_run_targets().size(), 4u);
    EXPECT_EQ(app::aces_run_targets()[0].device, "cuda");
#endif
    EXPECT_EQ(app::default_aces_target().toStdString(), app::aces_run_targets()[0].key);
    // No log copy: no --log. A LogC4 choice carries the curve and the formats.
    EXPECT_FALSE(app::aces_cli_arguments(s).contains("--log"));
    s.log_curve = "logc4";
    s.log_formats = "dpx10,prores422hq";
    const QStringList l = app::aces_cli_arguments(s);
    EXPECT_EQ(l.at(l.indexOf("--log") + 1), "logc4");
    EXPECT_EQ(l.at(l.indexOf("--log-format") + 1), "dpx10,prores422hq");
    EXPECT_EQ(app::aces_log_choices().front().key, "");
    bool has_dpx = false;
    for (const auto& c : app::aces_log_choices()) has_dpx = has_dpx || c.key == "dpx10";
    EXPECT_TRUE(has_dpx);
}

TEST(AcesMaster, SumsUpTheRunsProvenance) {
    const auto d = aces_tmp("provenance");
    EXPECT_FALSE(app::read_aces_provenance(d));
    write_text(d / "provenance.json",
               json{{"device", "cuda"}, {"runtime", "libtorch"}, {"appearance_constraint_pass", true}, {"luminance_guard", true},
                    {"frames", json::array({{{"ms", 300.0}, {"reconstructed_fraction", 0.02}, {"remaining_display_errors", 0},
                                             {"new_negative_luminance", 0}},
                                            {{"ms", 400.0}, {"reconstructed_fraction", 0.04}, {"remaining_display_errors", 0},
                                             {"new_negative_luminance", 0}}})}}
                   .dump());
    auto s = app::read_aces_provenance(d);
    ASSERT_TRUE(s);
    EXPECT_EQ(s->frames, 2u);
    EXPECT_DOUBLE_EQ(s->mean_ms, 350.0);
    EXPECT_NEAR(s->mean_reconstructed_fraction, 0.03, 1e-12);
    EXPECT_TRUE(s->appearance_pass);
    const std::string t = app::aces_summary_text(*s);
    EXPECT_NE(t.find("2 masters written on cuda (libtorch), 350 ms a frame"), std::string::npos) << t;
    EXPECT_NE(t.find("within 1 code"), std::string::npos) << t;
    EXPECT_EQ(t.find("LogC4"), std::string::npos) << t;
    // Camera-log copies are named in the summary.
    auto j = json::parse(std::ifstream(d / "provenance.json"));
    j["log_delivery"] = {{"curve", "ARRI LogC4"},
                         {"files", json::array({{{"kind", "10-bit DPX per frame (RGB)"}}, {{"kind", "ProRes 422 HQ, 10-bit 4:2:2 (lossy)"}}})}};
    write_text(d / "provenance.json", j.dump());
    const std::string t2 = app::aces_summary_text(*app::read_aces_provenance(d));
    EXPECT_NE(t2.find("ARRI LogC4 copies: 10-bit DPX per frame (RGB), ProRes 422 HQ, 10-bit 4:2:2 (lossy)."), std::string::npos) << t2;
}

TEST(AcesMaster, OpensFromTheDeliverMenuAndWaitsForWhatItNeeds) {
    QSettings().clear();
    const auto root = aces_tmp("dialog");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    const auto frames = root / "frames";
    write_text(frames / "a.png", "x");
    app::MainWindow w(false);
    w.set_model_roots({root});
    ASSERT_NE(w.action("aces-master"), nullptr);
    EXPECT_EQ(w.action("aces-master")->text(), "Learned ACES 2.0 master…");
    w.run("aces-master");
    auto* d = static_cast<app::AcesMasterDialog*>(w.findChild<QDialog*>("acesMaster"));   // no Q_OBJECT: found as a QDialog
    ASSERT_NE(d, nullptr);
    auto* pkg = d->findChild<QComboBox*>("acesPackage");
    ASSERT_NE(pkg, nullptr);
    EXPECT_GE(pkg->findData(QString::fromStdString((root / "pkg").string())), 0);
    EXPECT_TRUE(d->findChild<QCheckBox*>("acesGuard")->isChecked());   // the package's default
    d->set_input(frames);
    // No ACES-capable rudra-native here: Start stays off and says why.
    d->set_cli(root / "missing-rudra-native");
    QString why;
    EXPECT_FALSE(d->ready(&why));
    EXPECT_EQ(why, "Choose a rudra-native built with ACES v2.");
    EXPECT_FALSE(d->findChild<QPushButton*>("acesStart")->isEnabled());
    EXPECT_FALSE(d->running());
    EXPECT_FALSE(app::cli_has_aces_v2(root / "missing-rudra-native"));
    // The suggested output folder sits beside the frames and does not exist yet.
    const QString out = d->findChild<QLineEdit*>("acesOut")->text();
    EXPECT_TRUE(out.endsWith("frames_aces_master")) << out.toStdString();
    EXPECT_FALSE(QFileInfo::exists(out));
}

TEST(AcesMaster, PutsTheConfiguredRuntimeFoldersFirstOnThePath) {
    QSettings().clear();
    const QString before = app::aces_child_environment().value("PATH");
    QSettings().setValue("aces/path_prepend", QStringList{"/opt/torch/lib", "/opt/ort/lib"});
    const QString path = app::aces_child_environment().value("PATH");
#ifdef _WIN32
    EXPECT_TRUE(path.startsWith("/opt/torch/lib;/opt/ort/lib;")) << path.toStdString();
#else
    EXPECT_TRUE(path.startsWith("/opt/torch/lib:/opt/ort/lib:")) << path.toStdString();
#endif
    EXPECT_TRUE(path.endsWith(before));
    QSettings().clear();
}

#ifndef _WIN32
// The whole run against a stand-in rudra-native (a shell script): progress from
// its per-frame lines, the summary from its provenance.json.
TEST(AcesMaster, RunsTheCommandAndReportsItsMasters) {
    QSettings().clear();
    const auto root = aces_tmp("run");
    write_text(root / "pkg" / "manifest.json", aces_manifest_any_target().dump());
    for (const char* f : {"a.png", "b.png"}) write_text(root / "frames" / f, "x");
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/bin/sh
[ "$1" = "aces-v2-serve" ] && exit 3
if [ "$#" -lt 3 ]; then echo "usage: rudra-native aces-v2 <package> <image|folder> --out <dir>" >&2; exit 64; fi
out=""; prev=""
for a in "$@"; do [ "$prev" = "--out" ] && out="$a"; prev="$a"; done
mkdir -p "$out"
echo "a.png -> a.exr  100 ms  remaining_display_errors=0"
echo "b.png -> b.exr  300 ms  remaining_display_errors=0"
printf '%s' '{"device":"cpu","runtime":"libtorch","appearance_constraint_pass":true,"luminance_guard":true,"frames":[{"ms":100,"reconstructed_fraction":0.1,"remaining_display_errors":0,"new_negative_luminance":0},{"ms":300,"reconstructed_fraction":0.3,"remaining_display_errors":0,"new_negative_luminance":0}]}' > "$out/provenance.json"
exit 0
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    EXPECT_TRUE(app::cli_has_aces_v2(cli));
    app::AcesMasterDialog d(nullptr, {root}, root / "frames");
    d.set_cli(cli);
    QString why;
    ASSERT_TRUE(d.ready(&why)) << why.toStdString();
    EXPECT_TRUE(d.findChild<QPushButton*>("acesStart")->isEnabled());
    d.start();
    ASSERT_TRUE(wait_for([&] { return !d.running(); }));
    const QString status = d.findChild<QLabel*>("acesStatus")->text();
    EXPECT_TRUE(status.startsWith("2 masters written on cpu (libtorch), 200 ms a frame")) << status.toStdString();
    EXPECT_EQ(d.findChild<QProgressBar*>("acesProgress")->value(), 2);
    EXPECT_TRUE(d.findChild<QPlainTextEdit*>("acesLog")->toPlainText().contains("b.png -> b.exr"));
    // The summary stays; the folder now exists, so Start waits for a new one.
    EXPECT_FALSE(d.findChild<QPushButton*>("acesStart")->isEnabled());
    EXPECT_TRUE(d.findChild<QPushButton*>("acesOpenOut")->isEnabled());
    QSettings().clear();
}
#endif

#ifndef _WIN32
TEST(AcesMaster, CancelStopsTheCommandAndSaysWhatIsLeft) {
    QSettings().clear();
    const auto root = aces_tmp("cancel");
    write_text(root / "pkg" / "manifest.json", aces_manifest_any_target().dump());
    for (const char* f : {"a.png", "b.png"}) write_text(root / "frames" / f, "x");
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/bin/sh
[ "$1" = "aces-v2-serve" ] && exit 3
if [ "$#" -lt 3 ]; then echo "usage: rudra-native aces-v2 <package> <image|folder> --out <dir>" >&2; exit 64; fi
echo "a.png -> a.exr  100 ms  remaining_display_errors=0"
exec sleep 30
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::AcesMasterDialog d(nullptr, {root}, root / "frames");
    d.set_cli(cli);
    d.start();
    ASSERT_TRUE(wait_for([&] { return d.findChild<QProgressBar*>("acesProgress")->value() == 1; }));
    EXPECT_TRUE(d.findChild<QPushButton*>("acesCancel")->isEnabled());
    d.cancel();
    ASSERT_TRUE(wait_for([&] { return !d.running(); }, 5000));
    EXPECT_TRUE(d.findChild<QLabel*>("acesStatus")->text().startsWith("Cancelled after 1 of 2 frames"));
    QSettings().clear();
}
#endif

#ifndef _WIN32
// The model kept loaded: a stand-in `aces-v2-serve` (Python) answers preview,
// view and master over JSON lines; the dialog shows the frame and masters
// through it without starting another process.
TEST(AcesMaster, PreviewsAndMastersThroughTheLoadedModel) {
    QSettings().clear();
    const auto root = aces_tmp("engine");
    write_text(root / "pkg" / "manifest.json", aces_manifest_any_target().dump());
    for (const char* f : {"a.png", "b.png"}) write_text(root / "frames" / f, "x");
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/usr/bin/env python3
import json, os, sys
a = sys.argv[1:]
if a[:2] == ["aces-v2", "--help"]:
    sys.stderr.write("usage: rudra-native aces-v2 <package> <image|folder> --out <dir>\n"); sys.exit(64)
if not a or a[0] != "aces-v2-serve": sys.exit(2)
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 1234.0})
for line in sys.stdin:
    r = json.loads(line); op = r.get("op")
    if op == "quit": break
    if op == "preview":
        say({"id": r["id"], "ok": True, "width": 4, "height": 2, "bits": 8, "ms": 12.0, "reconstructed_fraction": 0.25,
             "peak": 9.5, "peak_plain": 3.0, "remaining_display_errors": 0, "new_negative_luminance": 0})
    elif op == "view":
        with open(r["out"], "wb") as f: f.write(b"P6\n4 2\n255\n" + bytes([200, 100, 50]) * 8)
        say({"id": r["id"], "ok": True, "path": r["out"], "width": 4, "height": 2, "ms": 3.0, "ev": r["ev"], "mode": r["mode"]})
    elif op == "master":
        os.makedirs(r["out"])
        for i, s in enumerate(r["sources"]):
            n = os.path.splitext(os.path.basename(s))[0]
            say({"id": r["id"], "progress": {"index": i + 1, "total": len(r["sources"]), "source": os.path.basename(s),
                                             "exr": n + ".exr", "ms": 50.0, "remaining_display_errors": 0}})
        json.dump({"device": "cpu", "runtime": "libtorch", "appearance_constraint_pass": True, "luminance_guard": True,
                   "frames": [{"ms": 50.0, "reconstructed_fraction": 0.25, "remaining_display_errors": 0,
                               "new_negative_luminance": 0}] * len(r["sources"])}, open(os.path.join(r["out"], "provenance.json"), "w"))
        say({"id": r["id"], "ok": True, "done": True, "cancelled": False, "frames": len(r["sources"])})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::AcesMasterDialog d(nullptr, {root}, root / "frames");
    d.set_cli(cli);
    ASSERT_TRUE(wait_for([&] { return d.engine()->state() == app::AcesEngine::State::Ready; }))
        << d.engine()->status_text().toStdString();
    EXPECT_EQ(d.engine()->status_text(), "ACES model ready on cpu (libtorch), loaded in 1.2 s");
    // The first frame is previewed as soon as the model is ready.
    auto* image = d.findChild<QLabel*>("acesPreviewImage");
    ASSERT_TRUE(wait_for([&] { return !image->pixmap().isNull() && !d.preview_busy(); }));
    EXPECT_TRUE(d.findChild<QLabel*>("acesPreviewStats")->text().contains("25.00 % reconstructed"));
    // Exposure, mode and frame changes ask again.
    d.set_preview_ev(-4.0);
    d.set_preview_mode("split");
    d.preview_frame(1);
    ASSERT_TRUE(wait_for([&] { return !d.preview_busy(); }));
    EXPECT_EQ(d.findChild<QLabel*>("acesEvValue")->text(), "-4.0 EV");
    // Start masters through the loaded model: no second process, progress per frame.
    ASSERT_TRUE(d.ready());
    d.start();
    EXPECT_TRUE(d.running());
    ASSERT_TRUE(wait_for([&] { return !d.running(); }));
    EXPECT_TRUE(d.findChild<QLabel*>("acesStatus")->text().startsWith("2 masters written on cpu (libtorch), 50 ms a frame"))
        << d.findChild<QLabel*>("acesStatus")->text().toStdString();
    EXPECT_TRUE(d.findChild<QPlainTextEdit*>("acesLog")->toPlainText().contains("loaded model"));
    EXPECT_EQ(d.findChild<QProgressBar*>("acesProgress")->value(), 2);
    EXPECT_EQ(d.engine()->state(), app::AcesEngine::State::Ready);   // still loaded afterwards
    QSettings().clear();
}

TEST(AcesMaster, TheMainViewerShowsFramesThroughTheLoadedModel) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode in this build";
#else
    QSettings().clear();
    const auto root = aces_tmp("viewer_route");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    std::filesystem::create_directories(root / "frames");
    for (const char* f : {"a.png", "b.png"}) {
        QImage img(4, 2, QImage::Format_RGB888);
        img.fill(QColor(200, 120, 60));
        ASSERT_TRUE(img.save(QString::fromStdString((root / "frames" / f).string())));
    }
    const auto log = root / "requests.jsonl";
    const auto cli = root / "rudra-native";
    write_text(cli, std::string(R"(#!/usr/bin/env python3
import json, struct, sys
LOG = ")") + log.string() + R"("
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 10.0})
for line in sys.stdin:
    r = json.loads(line)
    open(LOG, "a").write(line)
    if r.get("op") == "quit": break
    if r.get("op") == "preview":
        for k, v in (("model_out", 2.0), ("baseline_out", 1.0)):
            if k in r: open(r[k], "wb").write(struct.pack("<24f", *([v] * 24)))
        say({"id": r["id"], "ok": True, "width": 4, "height": 2, "bits": 8, "ms": 5.0, "reconstructed_fraction": 0.5,
             "peak": 2.0, "peak_plain": 1.0, "remaining_display_errors": 0, "new_negative_luminance": 0})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    w.set_model_roots({root});
    app::AcesEngine::Config c;
    c.cli = cli;
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    w.run("source-aces");   // 1.5.2: only an ACES source starts on the learned model
    w.open_source(QString::fromStdString((root / "frames").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 0; })) << w.problem().toStdString();
    EXPECT_TRUE(w.frame_info().contains("learned ACES 2.0, 4x2")) << w.frame_info().toStdString();
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 1; }));
    // The viewer's requests leave the ACES window's kept frame alone and ask for the raw master.
    std::ifstream in(log);
    std::string line, last;
    while (std::getline(in, line))
        if (line.find("\"preview\"") != std::string::npos) last = line;
    EXPECT_NE(last.find("\"keep\":false"), std::string::npos) << last;
    EXPECT_NE(last.find("model_out"), std::string::npos);
    EXPECT_NE(last.find("b.png"), std::string::npos);
    // Off: the legacy path shows frames again, nothing more goes to the model.
    w.set_aces_viewer(false);
    EXPECT_FALSE(w.aces_routed());
    // 10 Dec 2026: switched away, the Model card says the model is loaded and the way back is shown, Reflection or not.
    auto* card = w.findChild<QLabel*>("ckpt");
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(card->text().contains("loaded; the viewer shows the analytic picture")) << card->text().toStdString();
    auto* back = w.findChild<QPushButton*>("reflRoute");
    ASSERT_NE(back, nullptr);
    EXPECT_FALSE(back->isHidden());
    EXPECT_EQ(back->text(), "Back to the learned ACES picture");
    // Use in Model packages shows the model's picture again (it was left on the analytic picture).
    (void)w.use_aces_package(root / "pkg");
    EXPECT_TRUE(w.aces_routed());
    QSettings().clear();
#endif
}

// 11 Dec 2026 (audit M1): the learned playback cache belongs to the model that made it. Use on another package, or
// another target, used to keep the old model's frames (RAM and the disk cache), so playback changed model mid-shot.
TEST(AcesMaster, ThePlaybackCacheKeyNamesTheModelThatMadeTheFrames) {
    QSettings().clear();
    const auto root = aces_tmp("cache-key-model");
    write_text(root / "a" / "manifest.json", aces_manifest(true, true).dump());
    write_text(root / "b" / "manifest.json", aces_manifest(true, true).dump());
    app::MainWindow w(false);
    const auto cli = root / "no-such-rudra-native";   // the engine need not load: the key is what was asked for
    w.aces_engine()->start({cli, root / "a", "libtorch", "cuda", 2});
    const QString a = w.aces_cache_key();
    w.aces_engine()->start({cli, root / "b", "libtorch", "cuda", 2});
    const QString b = w.aces_cache_key();
    w.aces_engine()->start({cli, root / "b", "libtorch", "cpu", 2});
    const QString b_cpu = w.aces_cache_key();
    EXPECT_NE(a, b);
    EXPECT_NE(b, b_cpu);
    // The same package updated in place (its manifest rewritten) is another model too.
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    write_text(root / "b" / "manifest.json", aces_manifest(true, false).dump());
    EXPECT_NE(w.aces_cache_key(), b_cpu);
    QSettings().clear();
}

// 11 Dec 2026 (refactor of the disk cache's folder names): the names are what finds frames already on disk, so they
// must not change. Written against the code before the refactor; both names are spelt out here on purpose.
TEST(AcesMaster, TheDiskCacheFoldersKeepTheirNames) {
#ifndef RUDRA_HAVE_STILL_DECODE
    // RC1 (19 Dec 2026): without still decode open_source says so in a modal box that nothing answers offscreen,
    // and the Qt shell job (no OpenCV) waited on it until its 6-hour limit (native runs 49652839372, 50095167609).
    GTEST_SKIP() << "no still decode in this build";
#else
    QSettings().clear();
    const auto root = aces_tmp("disk-names");
    auto& disk = app::DiskFrameCache::instance();
    disk.set_root(QString::fromStdString((root / "diskcache").string()));
    std::filesystem::create_directories(root / "frames");
    for (const char* f : {"a.png", "b.png", "c.png"}) {
        QImage img(4, 2, QImage::Format_RGB888);
        img.fill(QColor(120, 110, 100));
        ASSERT_TRUE(img.save(QString::fromStdString((root / "frames" / f).string())));
    }
    app::MainWindow w(false);
    w.open_source(QString::fromStdString((root / "frames").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.frame_count() == 3; })) << w.problem().toStdString();
    w.aces_cache_fresh();
    // A folder shot is named by the folder (its own size and time) and every frame's size and time (the sequence
    // identity; before the 11 Dec fix it was always empty, see aces_master.cpp sequence_identity).
    QCryptographicHash h(QCryptographicHash::Sha1);
    for (const auto& f : w.frames()) {
        const QFileInfo fi(app::from_path(f));
        const qint64 v[2] = {fi.size(), fi.lastModified().toMSecsSinceEpoch()};
        h.addData(QByteArrayView(reinterpret_cast<const char*>(v), sizeof v));
    }
    const QString seq = QStringLiteral("|seq:") + QString::fromLatin1(h.result().toHex().left(16));
    const QString source = QFileInfo(QString::fromStdString((root / "frames").string())).absoluteFilePath();
    const QString key = w.aces_cache_key();
    // Paused (full-size) frames.
    EXPECT_EQ(w.aces_full_disk_id(), app::DiskFrameCache::shot_id(key + seq + QStringLiteral("|full"), source));
    // Playback frames: one put under the playback name is counted as cached.
    const int W = 4, H = 2;
    PlanarBuffer m(3, H, W), b(3, H, W), sd(3, H, W);
    app::CachedFrame f{std::make_shared<const NetworkLinearImage>(m), std::make_shared<const NetworkLinearImage>(b),
                       std::make_shared<const SdrImage>(sd), std::vector<float>(std::size_t(W) * H)};
    EXPECT_EQ(w.aces_cached_frames(), 0);
    disk.put(app::DiskFrameCache::shot_id(key + seq, source), 1, f);
    EXPECT_EQ(w.aces_cached_frames(), 1);
    disk.flush();
    // A frame rendered again in place (same name, a new time), opened in a new window as after a restart: another
    // folder, so the old render is not served (audit M1).
    const QString before = w.aces_full_disk_id();
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    {
        QImage img(4, 2, QImage::Format_RGB888);
        img.fill(QColor(10, 20, 30));
        ASSERT_TRUE(img.save(QString::fromStdString((root / "frames" / "b.png").string())));
    }
    app::MainWindow w2(false);
    w2.open_source(QString::fromStdString((root / "frames").string()), true);
    ASSERT_TRUE(wait_for([&] { return w2.frame_count() == 3; })) << w2.problem().toStdString();
    w2.aces_cache_fresh();
    EXPECT_NE(w2.aces_full_disk_id(), before);
    EXPECT_EQ(w2.aces_cached_frames(), 0);
    disk.clear();
    disk.set_root(QString());
    QSettings().clear();
#endif
}

TEST(AcesMaster, EngineThatCannotLoadSaysWhy) {
    QSettings().clear();
    const auto root = aces_tmp("engine-fail");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/bin/sh
[ "$1" = "aces-v2" ] && { echo "usage: rudra-native aces-v2 <package> <image|folder> --out <dir>" >&2; exit 64; }
echo '{"event":"error","error":"This build has no LibTorch.","detail":""}'
exit 2
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::AcesEngine e(nullptr);
    int changes = 0;
    QObject owner;
    e.listen(&owner, [&] { ++changes; });
    e.start({cli, root / "pkg", "libtorch", "cpu", 2});
    ASSERT_TRUE(wait_for([&] { return e.state() == app::AcesEngine::State::Failed; }));
    EXPECT_EQ(e.status_text(), "ACES model failed: This build has no LibTorch.");
    EXPECT_GE(changes, 2);   // loading, then failed
    bool answered = false;
    e.request(QJsonObject{{"op", "preview"}}, [&](const QJsonObject& o) { answered = !o.value("ok").toBool(); });
    EXPECT_TRUE(answered);   // not ready: answered at once, with the reason
    QSettings().clear();
}
#endif

// ---------------------------------------------------------------------------
// The Deliver tab (27 Oct 2026, deliver_choice.hpp): learned ACES 2.0 or
// analytic; still, sequence or MOV; EXR 32/16-bit or DPX 10-bit; a 10- or
// 16-bit movie.
// ---------------------------------------------------------------------------

TEST(Deliver, PrecisionFormatsStayConsistentAcrossPathsAndRequests) {
    app::DeliverChoice c;
    c.output = "sequence";
    for (const char* id : {"dpx10", "dpx12", "dpx16", "tiff16"}) {
        c.image = id;
        const auto choice = app::deliver_fit(c, true, false, true);
        EXPECT_EQ(choice.image, id);
        EXPECT_EQ(app::render_ext(choice), choice.dpx() ? "dpx" : "tif");
        EXPECT_EQ(app::aces_deliver_fields(choice)["log_formats"].toString(), id);
        EXPECT_EQ(app::deliver_fit(c, false, false, true).image, "exr32");
        EXPECT_TRUE(app::deliver_signal(choice, true).container.contains(choice.image_label()));
    }
    c.output = "movie";
    for (const char* id : {"dnxhr_hqx", "dnxhr_444"}) {
        c.codec = id;
        const auto choice = app::deliver_fit(c, true, true, false);
        EXPECT_EQ(app::render_ext(choice), "mxf");
        EXPECT_EQ(app::aces_deliver_fields(choice)["log_formats"].toString(), id);
        EXPECT_TRUE(app::deliver_signal(choice, true).container.contains("MXF OP1a"));
        EXPECT_FALSE(app::deliver_fit(c, false, true, false).dnx());
    }
}

TEST(Deliver, ChoicesMapToTheEnginesFields) {
    app::DeliverChoice c;   // a still, 32-bit float EXR in ACES 2065-1
    auto f = app::aces_deliver_fields(c);
    EXPECT_EQ(f.value("exr").toString(), "float");
    EXPECT_EQ(f.value("exr_gamut").toString(), "ap0");
    EXPECT_FALSE(f.contains("log"));
    c.image = "exr16";
    c.gamut = "acescg";
    f = app::aces_deliver_fields(c);
    EXPECT_EQ(f.value("exr").toString(), "half");
    EXPECT_EQ(f.value("exr_gamut").toString(), "acescg");
    c.image = "dpx10";
    c.encoding = "pq";
    f = app::aces_deliver_fields(c);
    EXPECT_EQ(f.value("exr").toString(), "none");
    EXPECT_EQ(f.value("log").toString(), "pq1000");
    EXPECT_EQ(f.value("log_formats").toString(), "dpx10");
    c.output = "movie";
    c.bits = 16;
    c.encoding = "logc4";
    f = app::aces_deliver_fields(c);
    EXPECT_EQ(f.value("log_formats").toString(), "mov16");
    EXPECT_EQ(f.value("exr").toString(), "none");
    c.keep_exr = true;
    c.bits = 10;
    c.codec = "prores4444";
    f = app::aces_deliver_fields(c);
    EXPECT_EQ(f.value("log_formats").toString(), "prores4444");
    EXPECT_EQ(f.value("exr").toString(), "float");
    // The analytic movie formats the export queue takes.
    EXPECT_EQ(app::analytic_movie_format(c), "prores4444_logc4");
    c.codec = "prores422hq";
    c.encoding = "pq";
    EXPECT_EQ(app::analytic_movie_format(c), "prores422hq");
    c.bits = 16;
    EXPECT_EQ(app::analytic_movie_format(c), "rgb16mov");
}

TEST(Deliver, TheOutputSizeGoesToTheEngineOnlyWhenItIsNotTheSources) {
    // 1.3 (23 Nov 2026): Deliver's Output size.
    app::DeliverChoice c;
    EXPECT_FALSE(app::aces_deliver_fields(c).contains("output_size"));
    c.size = "2x";
    EXPECT_EQ(app::aces_deliver_fields(c).value("output_size").toString(), "2x");
    c.output = "movie";
    EXPECT_EQ(app::aces_deliver_fields(c).value("output_size").toString(), "2x");
    c.size = "8k";
    EXPECT_EQ(app::deliver_fit(c, true, true, false).size, "source");
    c.size = "hd";
    EXPECT_EQ(app::deliver_fit(c, false, false, true).size, "hd");
}

TEST(Deliver, TheAnalyticSourceKeepsWhatItCanWrite) {
    app::DeliverChoice c;
    c.image = "dpx10";
    c.gamut = "acescg";
    c.output = "movie";
    c.bits = 16;
    c.encoding = "logc4";
    // A single still has no movie.
    EXPECT_EQ(app::deliver_fit(c, true, false, false).output, "still");
    // The learned source takes everything.
    EXPECT_EQ(app::deliver_fit(c, true, true, false), c);
    // The analytic master: EXR 32-bit, ACES 2065-1 or linear Rec.2020, a 16-bit movie in PQ.
    const auto a = app::deliver_fit(c, false, true, false);
    EXPECT_EQ(a.image, "exr32");
    EXPECT_EQ(a.gamut, "acescg");   // RUDRA 1.1: the analytic EXR keeps ACEScg (four containers)
    EXPECT_EQ(a.encoding, "pq");
    c.bits = 10;
    EXPECT_EQ(app::deliver_fit(c, false, true, false).encoding, "logc4");   // a movie's ProRes takes a log
    EXPECT_EQ(app::deliver_fit(c, false, false, true).encoding, "pq");      // a folder's movie is PQ
    // The analytic EXR keeps its words; the button too.
    app::DeliverChoice d;
    const auto sig = app::deliver_signal(app::deliver_fit(d, false, false, false), false);
    EXPECT_EQ(sig.container, "OpenEXR — ACES 2065-1");
    EXPECT_EQ(sig.primaries, "AP0 (ST 2065-4)");
    EXPECT_EQ(app::deliver_button_text(d, false), "Master EXR");
    EXPECT_EQ(app::deliver_button_text(d, true), "Render EXR");
    d.output = "movie";
    d.bits = 16;
    EXPECT_EQ(app::deliver_signal(d, true).container, "MOV — RGB 16-bit");
    EXPECT_EQ(app::deliver_button_text(d, true), "Render MOV");
}

#ifdef RUDRA_HAVE_STILL_DECODE
// 1.5 Step 18 (2 Dec 2026): Deliver presets per screen (deliver_choice.hpp, step18_show_at_best_1_5.json).
TEST(DeliverPreset, EachPresetSetsItsFieldsForAMovieAFolderAndAStill) {
    for (const bool aces : {true, false}) {
        app::DeliverChoice c;
        c.encoding = "logc4", c.codec = "prores4444", c.bits = 16, c.exr_compression = "piz", c.gamut = "acescg";
        // HDR TV: a movie in PQ at 1,000 nits, 10-bit; HEVC HDR10 on the learned route, ProRes 422 HQ on the analytic one
        const auto tv = app::deliver_with_preset(c, "hdr_tv_1000", aces, true, false);
        EXPECT_EQ(tv.output, "movie");
        EXPECT_EQ(tv.encoding, "pq");
        EXPECT_EQ(tv.pq_peak, 1000);
        EXPECT_EQ(tv.bits, 10);
        EXPECT_EQ(tv.codec, aces ? "hevc10" : "prores422hq");
        EXPECT_EQ(app::deliver_with_preset(c, "hdr_tv_1000", aces, false, true).output, "movie");   // a folder
        EXPECT_EQ(app::deliver_with_preset(c, "hdr_tv_1000", aces, false, false).output, "still");  // a still
        // iPhone and YouTube: HLG, 10-bit; ProRes 422 HQ on the learned route, HEVC (the export queue's "hlg") on the
        // analytic one (1.5, 3 Dec 2026); a folder's movie on the analytic route is PQ
        const auto web = app::deliver_with_preset(c, "phone_web_hlg", aces, true, false);
        EXPECT_EQ(web.output, "movie");
        EXPECT_EQ(web.encoding, "hlg");
        EXPECT_EQ(web.bits, 10);
        EXPECT_EQ(web.codec, aces ? "prores422hq" : "hevc10");
        if (!aces) {
            EXPECT_EQ(app::analytic_movie_format(web), "hlg");
            EXPECT_EQ(app::deliver_with_preset(c, "phone_web_hlg", false, false, true).encoding, "pq");   // a folder
        }
        // The ACES master: a sequence in ACES 2065-1, uncompressed; half on the learned route, 32-bit on the analytic
        const auto am = app::deliver_with_preset(c, "aces_master", aces, true, false);
        EXPECT_EQ(am.output, "sequence");
        EXPECT_EQ(am.gamut, "ap0");
        EXPECT_EQ(am.exr_compression, "none");
        EXPECT_EQ(am.image, aces ? "exr16" : "exr32");
        EXPECT_EQ(app::deliver_with_preset(c, "aces_master", aces, false, false).output, "still");
    }
}

TEST(DeliverPreset, APresetIsWhatTheTabThenWritesAndAnUnknownIdChangesNothing) {
    app::DeliverChoice c;
    for (const auto& p : app::deliver_presets()) {
        const auto out = app::deliver_with_preset(c, p.id, true, true, false);
        EXPECT_EQ(out, app::deliver_fit(out, true, true, false)) << p.id.toStdString();   // already fitted
        EXPECT_FALSE(app::deliver_preset_fields(p.id, true, false).empty());
        EXPECT_FALSE(p.label.isEmpty());
    }
    EXPECT_TRUE(app::deliver_preset_fields("nope", true, false).empty());
    EXPECT_EQ(app::deliver_with_preset(c, "nope", true, true, false), app::deliver_fit(c, true, true, false));
}

TEST(DeliverPreset, ThePresetBoxReadsBackThePresetOrCustom) {
    app::DeliverChoice c;
    c.encoding = "logc4";
    EXPECT_EQ(app::deliver_preset_of(c, true, true, false), "custom");
    // Both routes (3 Dec 2026: on the analytic one HLG read back as HDR TV, the two presets being the same choices)
    for (const bool aces : {true, false})
        for (const auto& p : app::deliver_presets()) {
            const auto out = app::deliver_with_preset(c, p.id, aces, true, false);
            EXPECT_EQ(app::deliver_preset_of(out, aces, true, false), p.id) << p.id.toStdString() << (aces ? " learned" : " analytic");
        }
    auto tv = app::deliver_with_preset(c, "hdr_tv_1000", true, true, false);
    tv.pq_peak = 4000;                                      // changed by hand: no longer the preset
    EXPECT_EQ(app::deliver_preset_of(tv, true, true, false), "custom");
}

TEST(Deliver, RendersStillsSequencesAndMoviesThroughTheLoadedModel) {
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    QSettings().clear();
    const auto root = aces_tmp("deliver_route");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    std::filesystem::create_directories(root / "frames");
    std::filesystem::create_directories(root / "renders");
    for (const char* f : {"a.png", "b.png", "c.png"}) {
        QImage img(4, 2, QImage::Format_RGB888);
        img.fill(QColor(200, 120, 60));
        ASSERT_TRUE(img.save(QString::fromStdString((root / "frames" / f).string())));
    }
    const auto log = root / "requests.jsonl";
    const auto cli = root / "rudra-native";
    write_text(cli, std::string(R"(#!/usr/bin/env python3
import json, os, struct, sys
LOG = ")") + log.generic_string() + R"("
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 10.0})
for line in sys.stdin:
    r = json.loads(line)
    open(LOG, "a").write(line)
    op = r.get("op")
    if op == "quit": break
    if op == "preview":
        for k, v in (("model_out", 2.0), ("baseline_out", 1.0)):
            if k in r: open(r[k], "wb").write(struct.pack("<24f", *([v] * 24)))
        say({"id": r["id"], "ok": True, "width": 4, "height": 2, "bits": 8, "ms": 5.0, "reconstructed_fraction": 0.5,
             "peak": 2.0, "peak_plain": 1.0, "remaining_display_errors": 0, "new_negative_luminance": 0})
    elif op == "master":
        os.makedirs(r["out"], exist_ok=True)
        n = len(r.get("frames") or r["sources"])
        for i in range(n):
            say({"id": r["id"], "progress": {"index": i + 1, "total": n, "source": "x", "exr": "f%d.exr" % i, "ms": 40.0,
                                             "remaining_display_errors": 0}})
        json.dump({"device": "cpu", "runtime": "libtorch", "appearance_constraint_pass": True, "luminance_guard": True,
                   "frames": [{"ms": 40.0, "reconstructed_fraction": 0.5, "remaining_display_errors": 0,
                               "new_negative_luminance": 0}] * n}, open(os.path.join(r["out"], "provenance.json"), "w"))
        say({"id": r["id"], "ok": True, "done": True, "cancelled": False, "frames": n})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    w.set_model_roots({root});
    // Before the model is ready, the Deliver tab is the analytic master's.
    EXPECT_FALSE(w.deliver_aces());
    EXPECT_EQ(w.findChild<QPushButton*>("btnMaster")->text(), "Master EXR");
    EXPECT_FALSE(find<app::Seg>(w, "deliverSource")->button("aces")->isEnabled());
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    w.run("source-aces");   // 1.5.2: only an ACES source starts on the learned model
    w.open_source(QString::fromStdString((root / "frames").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 0; })) << w.problem().toStdString();
    EXPECT_TRUE(w.deliver_aces());
    EXPECT_EQ(w.findChild<QPushButton*>("btnMaster")->text(), "Render EXR");
    EXPECT_TRUE(w.findChild<QWidget*>("deliverAnalyticOptions")->isHidden());
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString((root / "renders").string()));
    w.findChild<QLineEdit*>("renderName")->setText("SH010");
    w.findChild<QSpinBox*>("renderStart")->setValue(1001);
    auto last_master = [&] {
        std::ifstream in(log);
        std::string line, last;
        while (std::getline(in, line))
            if (line.find("\"master\"") != std::string::npos) last = line;
        return last.empty() ? json() : json::parse(last);
    };
    // A still: the frame on screen, ACES 2065-1 as the ST 2065-4 container (half), numbered from the start frame.
    w.run("master");
    ASSERT_TRUE(wait_for([&] { return !w.aces_delivering(); }));
    auto r = last_master();
    ASSERT_FALSE(r.is_null());
    EXPECT_EQ(r["exr"], "half");
    EXPECT_EQ(r["exr_gamut"], "ap0");
    EXPECT_EQ(r["name"], "SH010");
    EXPECT_EQ(r["start"], 1001);
    ASSERT_EQ(r["sources"].size(), 1u);
    EXPECT_NE(r["sources"][0].get<std::string>().find("a.png"), std::string::npos);
    // Into the File's folder, as Nuke's Write: SH010.1001.exr (#### by default), made when missing.
    EXPECT_EQ(r["out"].get<std::string>(), (root / "renders").string());
    EXPECT_EQ(r["into_existing"], true);
    EXPECT_EQ(r["create_dirs"], true);
    EXPECT_EQ(r["padding"], 4);
    EXPECT_EQ(r["separator"], ".");
    EXPECT_EQ(w.findChild<QLineEdit*>("renderFile")->text().toStdString(),
              QDir::toNativeSeparators(QString::fromStdString((root / "renders" / "SH010.####.exr").string())).toStdString());
    EXPECT_TRUE(status_of(w).startsWith("Rendered 1 frame(s)")) << status_of(w).toStdString();
    // A sequence of 10-bit DPX in ACEScct: every frame, a new folder (nothing replaced).
    w.set_deliver("output", "sequence");
    w.set_deliver("image", "dpx10");
    w.set_deliver("encoding", "acescct");
    EXPECT_EQ(w.findChild<QComboBox*>("renderMode")->currentIndex(), 1);
    EXPECT_FALSE(w.findChild<QWidget*>("deliverEncodingRow")->isHidden());
    EXPECT_TRUE(w.findChild<QWidget*>("deliverGamutRow")->isHidden());
    EXPECT_EQ(w.findChild<QPushButton*>("btnMaster")->text(), "Render DPX");
    w.run("master");
    ASSERT_TRUE(wait_for([&] { return !w.aces_delivering(); }));
    r = last_master();
    EXPECT_EQ(r["exr"], "none");
    EXPECT_EQ(r["log"], "acescct");
    EXPECT_EQ(r["log_formats"], "dpx10");
    EXPECT_EQ(r["sources"].size(), 3u);
    EXPECT_EQ(r["out"].get<std::string>(), (root / "renders").string());
    EXPECT_TRUE(status_of(w).startsWith("Rendered 3 frame(s)")) << status_of(w).toStdString();
    // A 16-bit MOV in PQ (the ACES 2.0 HDR output) at 25 fps.
    w.set_deliver("output", "movie");
    w.set_deliver("bits", "16");
    w.set_deliver("encoding", "pq");
    w.set_deliver("fps", "25");
    EXPECT_FALSE(w.findChild<QWidget*>("deliverBitsRow")->isHidden());
    EXPECT_TRUE(w.findChild<QWidget*>("deliverCodecRow")->isHidden());
    EXPECT_FALSE(w.findChild<QWidget*>("deliverFpsRow")->isHidden());
    EXPECT_EQ(w.findChild<QLabel*>("containerField")->text(), "MOV — RGB 16-bit");
    w.run("master");
    ASSERT_TRUE(wait_for([&] { return !w.aces_delivering(); }));
    r = last_master();
    EXPECT_EQ(r["log"], "pq1000");
    EXPECT_EQ(r["log_formats"], "mov16");
    EXPECT_EQ(r["exr"], "none");
    EXPECT_DOUBLE_EQ(r["fps"].get<double>(), 25.0);
    // 10-bit: ProRes 422 HQ.
    w.set_deliver("bits", "10");
    EXPECT_EQ(app::aces_deliver_fields(w.deliver_effective()).value("log_formats").toString(), "prores422hq");
    // The analytic source again: its EXR master and words.
    w.set_deliver("source", "analytic");
    w.set_deliver("output", "still");
    EXPECT_FALSE(w.deliver_aces());
    EXPECT_EQ(w.findChild<QPushButton*>("btnMaster")->text(), "Master EXR");
    EXPECT_EQ(w.findChild<QLabel*>("containerField")->text(), "OpenEXR — ACES 2065-1");
    EXPECT_FALSE(w.findChild<QWidget*>("deliverAnalyticOptions")->isHidden());
    QSettings().clear();
}
#endif

// ---------------------------------------------------------------------------
// The AI fill (RUDRA layer 3, 27 Oct 2026, genfill_job.hpp): the learned EXR
// render's copy filled by the Wan2.1-VACE LoRA (rudra.genfill.run, a Python
// process speaking JSON lines). The fakes below stand in for the Python.
// ---------------------------------------------------------------------------
#include "genfill_job.hpp"
#include "genfill_swap.hpp"
#include "genfill_preview.hpp"

TEST(Deliver, TheAiFillIsForTheLearnedExrAndMovie) {
    app::DeliverChoice c;
    c.ai_fill = true;
    EXPECT_TRUE(app::ai_fill_possible(c, true));
    EXPECT_TRUE(app::deliver_fit(c, true, false, false).ai_fill);
    EXPECT_TRUE(app::deliver_fit(c, false, false, false).ai_fill);    // RUDRA 1.1: the analytic master in ACES 2065-1
    {
        app::DeliverChoice lin = c;
        lin.gamut = "linear";
        EXPECT_FALSE(app::deliver_fit(lin, false, false, false).ai_fill);   // read as AP1 it would be wrong
    }
    c.image = "exr16";
    EXPECT_TRUE(app::deliver_fit(c, true, false, true).ai_fill);
    c.image = "dpx10";
    EXPECT_FALSE(app::deliver_fit(c, true, false, true).ai_fill);
    c.image = "exr32";
    c.output = "movie";
    // 6 Nov 2026: the learned movie too (EXR masters, their fill, then the movie of the filled frames).
    EXPECT_TRUE(app::deliver_fit(c, true, true, false).ai_fill);
    EXPECT_TRUE(app::ai_fill_possible(c, true));
    EXPECT_FALSE(app::ai_fill_possible(c, false));   // the analytic movie: no such path yet
    // Thresholds stay in range, the shadow one below the highlight one.
    app::DeliverChoice d;
    d.ai.tau_high = 999;
    d.ai.tau_low = 300;
    d.ai.steps = 0;
    d.ai.seed = -4;
    const auto f = app::deliver_fit(d, true, false, false);
    EXPECT_EQ(f.ai.tau_high, 256);
    EXPECT_EQ(f.ai.tau_low, 64);
    EXPECT_EQ(f.ai.steps, 1);
    EXPECT_EQ(f.ai.seed, 0);
}

TEST(GenFill, ArgumentsCarryTheChoicesAndTheFolderIsNew) {
    app::GenFillSetup s{"/py", "/repo", "/models/wan", "/runs/lora.safetensors"};
    app::GenFillOptions o;
    o.tau_high = 245;
    o.tau_low = -1;
    o.seed = 7;
    o.steps = 12;
    o.prompt_highlight = "  warm sun  ";
    const QStringList a = app::genfill_arguments(s, o, "/r/SH010", "/r/SH010_aifill");
    const QStringList want{"-m", "rudra.genfill.run", "--master", "/r/SH010", "--out", "/r/SH010_aifill", "--base", "/models/wan",
                           "--lora", "/runs/lora.safetensors", "--tau-high", "245", "--tau-low", "-1", "--seed", "7",
                           "--steps", "12", "--json", "--prompt-highlight", "warm sun"};
    EXPECT_EQ(a, want);
    const auto root = aces_tmp("genfill-out");
    const QString m = QString::fromStdString((root / "SH010").string());
    std::filesystem::create_directories(root / "SH010");
    const auto same = [](const QString& p) { return QDir::fromNativeSeparators(p); };   // backslashes on Windows
    EXPECT_EQ(same(app::genfill_out_dir(m)), same(m + "_aifill"));
    std::filesystem::create_directories(root / "SH010_aifill");
    EXPECT_EQ(same(app::genfill_out_dir(m)), same(m + "_aifill_2"));
    write_text(root / "still.001001.exr", "x");
    EXPECT_EQ(same(app::genfill_out_dir(QString::fromStdString((root / "still.001001.exr").string()))),
              same(QString::fromStdString((root / "still.001001").string()) + "_aifill"));
}

#include <QCryptographicHash>
namespace {
// 1.5 final (7 Dec 2026): AI fill v3 is retired and the setup takes only a VERIFIED region LoRA (v5, else v4.3). A test's
// stand-in file is made to verify as v5 by seeding the SHA-256 cache genfill_file_sha256 keeps (path + size + time).
void seed_as_v5(const std::filesystem::path& lora) {
    const QString p = QString::fromStdString(lora.string());
    const QFileInfo fi(p);
    const QString key = QStringLiteral("genfill/sha256_cache/") +
                        QString::fromLatin1(QCryptographicHash::hash(p.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString stamp = QString::number(qulonglong(fi.size())) + QLatin1Char(':') + QString::number(fi.lastModified().toMSecsSinceEpoch());
    QSettings st;
    st.setValue(key, QStringList{stamp, QString::fromLatin1(app::kGenFillV5Sha256)});
    st.setValue("genfill/loraV5", p);
}
}  // namespace
#ifndef _WIN32
namespace {
// A stand-in for the Python: `<python> -m rudra.genfill.run ... --out X ... --json`.
std::filesystem::path fake_genfill(const std::filesystem::path& root, const std::string& body) {
    write_text(root / "repo" / "rudra" / "genfill" / "run.py", "# fake");
    write_text(root / "models" / "wan" / "transformer" / "config.json", "{}");
    write_text(root / "runs" / "rudra_genfill.safetensors", "x");
    seed_as_v5(root / "runs" / "rudra_genfill.safetensors");
    const auto py = root / "python";
    write_text(py, "#!/bin/sh\nout=\"\"\nwhile [ $# -gt 0 ]; do [ \"$1\" = \"--out\" ] && out=\"$2\"; shift; done\n" + body);
    std::filesystem::permissions(py, std::filesystem::perms::owner_all);
    QSettings st;
    st.setValue("genfill/python", QString::fromStdString(py.string()));
    st.setValue("genfill/repo", QString::fromStdString((root / "repo").string()));
    st.setValue("genfill/base", QString::fromStdString((root / "models" / "wan").string()));
    st.setValue("genfill/lora", QString::fromStdString((root / "runs" / "rudra_genfill.safetensors").string()));
    return py;
}
const char* kFillOk = R"(mkdir -p "$out"
echo '{"event":"ready","device":"cuda","load_seconds":3.0}'
echo 'a library line that is not JSON'
echo '{"event":"progress","window":1,"windows":1,"step":15,"steps":30}'
echo '{"event":"frame","index":1,"of":2,"file":"'"$out"'/a.exr","generated_fraction":0.01}'
echo '{"event":"frame","index":2,"of":2,"file":"'"$out"'/b.exr","generated_fraction":0.02}'
echo '{"event":"done","ok":true,"frames":2,"generated_fraction":0.015}'
)";
}  // namespace

TEST(GenFill, SetupSaysWhatIsMissing) {
    QSettings().clear();
    const auto root = aces_tmp("genfill-setup");
    fake_genfill(root, kFillOk);
    QSettings().setValue("genfill/search", false);   // this machine's own models must not stand in
    QString why;
    auto s = app::genfill_setup(&why);
    ASSERT_TRUE(s) << why.toStdString();
    EXPECT_TRUE(why.isEmpty());
    std::filesystem::remove(root / "runs" / "rudra_genfill.safetensors");
    EXPECT_FALSE(app::genfill_setup(&why));
    EXPECT_TRUE(why.contains("RUDRA AI fill v5") && why.contains("Model packages")) << why.toStdString();   // 1.5 final
    std::filesystem::remove_all(root / "models");
    EXPECT_FALSE(app::genfill_setup(&why));
    EXPECT_TRUE(why.contains("Wan2.1-VACE")) << why.toStdString();
    QSettings().setValue("genfill/repo", QString::fromStdString((root / "nowhere").string()));
    EXPECT_FALSE(app::genfill_setup(&why));
    EXPECT_TRUE(why.contains("repository")) << why.toStdString();
    QSettings().clear();
}

// 1.3.2 (end-user report, 27 Nov 2026): a Wan download that stopped has its small files, transformer/config.json
// among them, and was taken for the model. The weights its own index files name are there too, or it is not.
TEST(GenFill, AWanDownloadThatStoppedIsNotTakenForTheModel) {
    QSettings().clear();
    const auto root = aces_tmp("genfill-stopped");
    fake_genfill(root, kFillOk);
    QSettings().setValue("genfill/search", false);   // this machine's own models must not stand in
    const auto wan = root / "models" / "wan";
    write_text(wan / "transformer" / "diffusion_pytorch_model.safetensors.index.json",
               R"({"metadata": {}, "weight_map": {"a.weight": "diffusion_pytorch_model-00001-of-00002.safetensors",
                  "b.weight": "diffusion_pytorch_model-00002-of-00002.safetensors"}})");
    write_text(wan / "transformer" / "diffusion_pytorch_model-00001-of-00002.safetensors", "x");
    EXPECT_EQ(app::genfill_wan_missing(wan).toStdString(), "transformer/diffusion_pytorch_model-00002-of-00002.safetensors");
    QString why;
    EXPECT_FALSE(app::genfill_setup(&why));
    EXPECT_TRUE(why.contains("did not finish") && why.contains("carries on")) << why.toStdString();
    write_text(wan / "transformer" / "diffusion_pytorch_model-00002-of-00002.safetensors", "x");
    write_text(wan / "vae" / "config.json", "{}");
    EXPECT_EQ(app::genfill_wan_missing(wan).toStdString(), "vae/diffusion_pytorch_model.safetensors");
    write_text(wan / "vae" / "diffusion_pytorch_model.safetensors", "x");
    EXPECT_TRUE(app::genfill_wan_missing(wan).isEmpty());
    EXPECT_TRUE(app::genfill_setup(&why)) << why.toStdString();
    QSettings().clear();
}

// 4 Nov 2026: a saved base model that has gone is looked for again, here in a
// Hugging Face cache (HF_HUB_CACHE), and the one found is saved.
TEST(GenFill, SetupFindsTheBaseModelInAHuggingFaceCache) {
    QSettings().clear();
    const auto root = aces_tmp("genfill-search");
    fake_genfill(root, kFillOk);
    std::filesystem::remove_all(root / "models");
    // Nothing of this machine's before the cache: its model download folder is an empty one.
    QSettings().setValue("models/downloadRoot", QString::fromStdString((root / "downloads").string()));
    const auto hub = root / "hub";
    const auto snap = hub / "models--Wan-AI--Wan2.1-VACE-1.3B-diffusers" / "snapshots" / "abc123";
    write_text(snap / "transformer" / "config.json", "{}");
    write_text(hub / "models--Wan-AI--Wan2.1-VACE-1.3B-diffusers" / "refs" / "main", "abc123\n");
    const QByteArray old = qgetenv("HF_HUB_CACHE");
    qputenv("HF_HUB_CACHE", QByteArray::fromStdString(hub.string()));
    QString why;
    const auto s = app::genfill_setup(&why);
    if (old.isEmpty()) qunsetenv("HF_HUB_CACHE");
    else qputenv("HF_HUB_CACHE", old);
    ASSERT_TRUE(s) << why.toStdString();
    EXPECT_EQ(std::filesystem::weakly_canonical(s->base), std::filesystem::weakly_canonical(snap));
    EXPECT_EQ(std::filesystem::weakly_canonical(app::to_path(QSettings().value("genfill/base").toString())),
              std::filesystem::weakly_canonical(snap));
    QSettings().clear();
}

TEST(GenFill, TheJobReadsTheFillersLines) {
    QSettings().clear();
    const auto root = aces_tmp("genfill-job");
    fake_genfill(root, kFillOk);
    auto s = app::genfill_setup();
    ASSERT_TRUE(s);
    app::GenFillJob job(nullptr);
    std::vector<QString> events;
    bool finished = false, ok = false;
    QJsonObject last;
    const QString out = QString::fromStdString((root / "SH010_aifill").string());
    ASSERT_TRUE(job.start(*s, {}, QString::fromStdString((root / "SH010").string()), out,
                          [&](const QJsonObject& o) { events.push_back(o.value("event").toString()); },
                          [&](bool k, const QJsonObject& o) { finished = true; ok = k; last = o; }));
    ASSERT_TRUE(wait_for([&] { return finished; }));
    EXPECT_TRUE(ok);
    EXPECT_EQ(events, (std::vector<QString>{"ready", "progress", "frame", "frame", "done"}));
    EXPECT_EQ(last.value("frames").toInt(), 2);
    EXPECT_TRUE(std::filesystem::exists(root / "SH010_aifill"));
    // A failing fill says why (its own error line).
    fake_genfill(root, "echo '{\"event\":\"error\",\"ok\":false,\"error\":\"FileExistsError\",\"detail\":\"exists\"}'\nexit 2\n");
    finished = false;
    ASSERT_TRUE(job.start(*app::genfill_setup(), {}, "m", "o", {}, [&](bool k, const QJsonObject& o) { finished = true; ok = k; last = o; }));
    ASSERT_TRUE(wait_for([&] { return finished; }));
    EXPECT_FALSE(ok);
    EXPECT_EQ(last.value("error").toString(), "FileExistsError");
    // A crash without a line: the exit code and stderr.
    fake_genfill(root, "echo 'Traceback: boom' >&2\nexit 1\n");
    finished = false;
    ASSERT_TRUE(job.start(*app::genfill_setup(), {}, "m", "o", {}, [&](bool k, const QJsonObject& o) { finished = true; ok = k; last = o; }));
    ASSERT_TRUE(wait_for([&] { return finished; }));
    EXPECT_FALSE(ok);
    EXPECT_TRUE(last.value("error").toString().contains("exit 1"));
    EXPECT_TRUE(last.value("detail").toString().contains("boom"));
    // Cancel asks it (a "cancel" line on stdin); it stops at its next step.
    fake_genfill(root, "echo '{\"event\":\"ready\"}'\nread line\n[ \"$line\" = cancel ] && exit 0\nsleep 30\n");
    finished = false;
    ASSERT_TRUE(job.start(*app::genfill_setup(), {}, "m", "o", {}, [&](bool k, const QJsonObject& o) { finished = true; ok = k; last = o; }));
    EXPECT_TRUE(job.running());
    QString why;
    EXPECT_FALSE(job.start(*app::genfill_setup(), {}, "m", "o", {}, {}, &why));   // one at a time
    EXPECT_TRUE(why.contains("already running"));
    job.cancel();
    ASSERT_TRUE(wait_for([&] { return finished; }));
    EXPECT_TRUE(last.value("cancelled").toBool());
    // One that does not listen: a second Stop kills it.
    fake_genfill(root, "echo '{\"event\":\"ready\"}'\nexec sleep 30\n");
    finished = false;
    ASSERT_TRUE(job.start(*app::genfill_setup(), {}, "m", "o", {}, [&](bool k, const QJsonObject& o) { finished = true; ok = k; last = o; }));
    job.cancel();
    QCoreApplication::processEvents();
    EXPECT_TRUE(job.running());
    job.cancel();
    ASSERT_TRUE(wait_for([&] { return finished; }));
    EXPECT_TRUE(last.value("cancelled").toBool());
    QSettings().clear();
}

TEST(GenFill, TheDeliverTabOffersItAndRunsIt) {
    QSettings().clear();
    const auto root = aces_tmp("genfill-tab");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/usr/bin/env python3
import json, sys
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 10.0})
for line in sys.stdin:
    r = json.loads(line)
    if r.get("op") == "quit": break
    say({"id": r.get("id"), "ok": False, "error": "fake"})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    fake_genfill(root, kFillOk);
    app::MainWindow w(false);
    w.set_model_roots({root});
    w.set_deliver("ai_generation", "0");   // 21 Nov 2026: Reconstruct's switch, off as on a first run
    // RUDRA 1.1: offered for the analytic master in ACES 2065-1, not in linear Rec.2020.
    w.set_deliver("source", "analytic");
    EXPECT_FALSE(w.findChild<QWidget*>("deliverAiFill")->isHidden());
    w.session().set_container("linear");
    EXPECT_TRUE(w.findChild<QWidget*>("deliverAiFill")->isHidden());
    w.session().set_container("aces");
    app::AcesEngine::Config c;
    c.cli = cli;
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    w.set_deliver("source", "aces");
    ASSERT_TRUE(w.deliver_aces());
    EXPECT_FALSE(w.findChild<QWidget*>("deliverAiFill")->isHidden());
    EXPECT_TRUE(w.findChild<QWidget*>("deliverAiFillOptions")->isHidden());
    // 21 Nov 2026: Deliver's checkbox counts once Reconstruct > AI generation is on; the settings are there.
    EXPECT_FALSE(w.findChild<QWidget*>("deliverAiFill")->isEnabled());
    w.set_deliver("ai_fill", "1");
    EXPECT_FALSE(w.deliver_effective().ai_fill);
    EXPECT_TRUE(w.findChild<QWidget*>("deliverAiFillOptions")->isHidden());
    w.set_deliver("ai_generation", "1");
    EXPECT_TRUE(w.findChild<QWidget*>("deliverAiFill")->isEnabled());
    EXPECT_TRUE(w.deliver_effective().ai_fill);
    EXPECT_FALSE(w.findChild<QWidget*>("deliverAiFillOptions")->isHidden());
    EXPECT_TRUE(w.findChild<QLabel*>("deliverAiSetup")->text().startsWith("Ready")) << w.findChild<QLabel*>("deliverAiSetup")->text().toStdString();
    w.findChild<QSpinBox*>("deliverAiTauHigh")->setValue(245);
    w.set_deliver("ai_prompt_highlight", "warm sun");
    EXPECT_EQ(w.deliver_effective().ai.tau_high, 245);
    EXPECT_EQ(QSettings().value("deliver/aiTauHigh").toInt(), 245);
    EXPECT_EQ(QSettings().value("deliver/aiPromptHighlight").toString(), "warm sun");
    // DPX and movies have no AI fill.
    w.set_deliver("image", "dpx10");
    EXPECT_TRUE(w.findChild<QWidget*>("deliverAiFill")->isHidden());
    EXPECT_FALSE(w.deliver_effective().ai_fill);
    w.set_deliver("image", "exr32");
    EXPECT_TRUE(w.deliver_effective().ai_fill);
    // 1.5 final (7 Dec 2026): the AI fill is the region fill (v5), which reads the shot the master was made from:
    // with no shot open a run is refused with the reason, and nothing starts. (The filler's lines and the status
    // are covered by TheJobReadsTheFillersLines; the missing model by the setup tests.)
    std::filesystem::create_directories(root / "renders" / "SH010");
    QString why;
    EXPECT_FALSE(w.start_genfill(QString::fromStdString((root / "renders" / "SH010").string()), &why));
    EXPECT_TRUE(why.contains("open the shot")) << why.toStdString();
    EXPECT_FALSE(w.genfill_running());
    QSettings().clear();
}
#endif

// ---------------------------------------------------------------------------
// The batch queue (28 Oct 2026, batch_queue.hpp): shots rendered one after
// another through the learned ACES 2.0 model.
// ---------------------------------------------------------------------------

namespace {
const app::BatchShot* shot_named(const std::vector<app::BatchShot>& v, const QString& title) {
    for (const auto& s : v)
        if (s.title == title) return &s;
    return nullptr;
}
}  // namespace

TEST(Batch, GroupsMoviesSequencesAndStills) {
    const auto d = aces_tmp("batch_group");
    for (const char* f : {"clip.mov", "SH010.9.png", "SH010.10.png", "SH010.11.png", "SH020_0001.png", "plate.png",
                          "notes.txt", "SH030/a_01.tif", "SH030/a_02.tif"})
        write_text(d / f, "x");
    const auto shots = app::batch_shots_from({d});
    ASSERT_EQ(shots.size(), 5u);
    const auto* movie = shot_named(shots, "clip.mov");
    ASSERT_NE(movie, nullptr);
    EXPECT_EQ(movie->kind, "movie");
    const auto* seq = shot_named(shots, "SH010");
    ASSERT_NE(seq, nullptr);
    EXPECT_EQ(seq->kind, "sequence");
    ASSERT_EQ(seq->sources.size(), 3u);
    EXPECT_EQ(seq->sources[0].filename(), "SH010.9.png");    // by frame number, not by name
    EXPECT_EQ(seq->sources[2].filename(), "SH010.11.png");
    ASSERT_NE(shot_named(shots, "SH020_0001.png"), nullptr);  // a lone numbered still is a still
    EXPECT_EQ(shot_named(shots, "plate.png")->kind, "still");
    const auto* sub = shot_named(shots, "SH030");             // a sub-folder's sequence takes its name
    ASSERT_NE(sub, nullptr);
    EXPECT_EQ(sub->sources.size(), 2u);
    // Loose files are grouped the same way.
    const auto loose = app::batch_shots_from({d / "SH010.10.png", d / "SH010.9.png", d / "clip.mov"});
    ASSERT_EQ(loose.size(), 2u);
    EXPECT_EQ(loose[0].title, "SH010");
    EXPECT_EQ(loose[1].kind, "movie");
}

// 7 Dec 2026 (the review of 1.5): a queued shot's AI fill reads the shot's own source, route and first frame. It read
// the shot open in the window, so with v3 retired (every fill is the region fill, drawn from the source) a queued shot
// could be filled from another shot's picture.
TEST(Batch, AQueuedShotsAiFillReadsItsOwnSource) {
    const auto d = aces_tmp("batch_fill_source");
    for (const char* f : {"clip.mov", "plates/A.1001.png", "plates/A.1002.png", "plates/A.1003.png", "plates/B.1001.png",
                          "plates/B.1002.png", "plates/B.1003.png", "plates/notes.txt", "loose/C.9.png", "loose/C.10.png",
                          "loose/C.11.png", "other/still.webp"})
        write_text(d / f, "x");
    // A movie: the file itself; the frame an in-to-out range or a still starts at.
    app::BatchJob movie;
    movie.shot = {"clip.mov", "movie", {d / "clip.mov"}};
    movie.analytic = true;
    movie.choice.output = "sequence";
    movie.first = 12, movie.last = 40;
    QString why;
    auto s = app::batch_fill_source(movie, &why);
    ASSERT_TRUE(s) << why.toStdString();
    EXPECT_EQ(s->source, app::from_path(d / "clip.mov"));
    EXPECT_EQ(s->start, 12);
    EXPECT_EQ(s->condition, "bt1886");   // the analytic route's inverse
    movie.analytic = false;
    movie.first = movie.last = -1;
    s = app::batch_fill_source(movie, &why);
    ASSERT_TRUE(s) << why.toStdString();
    EXPECT_EQ(s->start, 0);
    EXPECT_EQ(s->condition, "aces");     // the learned route's
    movie.choice.output = "still";
    movie.first = movie.last = 7;
    s = app::batch_fill_source(movie, &why);
    ASSERT_TRUE(s) << why.toStdString();
    EXPECT_EQ(s->start, 7);
    // A sequence that shares its folder: the folder, and where the shot's first rendered frame is among its pictures.
    app::BatchJob seq;
    seq.shot = {"B", "sequence", {d / "plates" / "B.1001.png", d / "plates" / "B.1002.png", d / "plates" / "B.1003.png"}};
    seq.analytic = true;
    seq.choice.output = "sequence";
    s = app::batch_fill_source(seq, &why);
    ASSERT_TRUE(s) << why.toStdString();
    EXPECT_EQ(s->source, app::from_path(d / "plates"));
    EXPECT_EQ(s->start, 3);              // after A's three frames; notes.txt is not a picture
    seq.first = 1, seq.last = 2;         // in to out
    s = app::batch_fill_source(seq, &why);
    ASSERT_TRUE(s) << why.toStdString();
    EXPECT_EQ(s->start, 4);
    app::BatchJob still;                 // the frame on screen, as the window adds it
    still.shot = {"B.1002.png", "still", {d / "plates" / "B.1002.png"}};
    still.analytic = true;
    still.choice.output = "still";
    s = app::batch_fill_source(still, &why);
    ASSERT_TRUE(s) << why.toStdString();
    EXPECT_EQ(s->source, app::from_path(d / "plates"));
    EXPECT_EQ(s->start, 4);
    // Frames the fill would read in another order (9, 10, 11 are 10, 11, 9 by name): refused with the reason.
    app::BatchJob loose;
    loose.shot = {"C", "sequence", {d / "loose" / "C.9.png", d / "loose" / "C.10.png", d / "loose" / "C.11.png"}};
    loose.analytic = true;
    loose.choice.output = "sequence";
    EXPECT_FALSE(app::batch_fill_source(loose, &why));
    EXPECT_TRUE(why.contains("folder of their own")) << why.toStdString();
    // A picture the fill does not read.
    app::BatchJob webp;
    webp.shot = {"still.webp", "still", {d / "other" / "still.webp"}};
    webp.analytic = true;
    webp.choice.output = "still";
    EXPECT_FALSE(app::batch_fill_source(webp, &why));
    EXPECT_TRUE(why.contains("does not read")) << why.toStdString();
}

// The window's own fill still needs its shot; a fill whose source is named (the Queue's) does not ask for one.
TEST(Batch, AFillWithItsSourceNamedDoesNotNeedTheShotOpen) {
    QSettings().clear();
    const auto d = aces_tmp("batch_fill_named");
    write_text(d / "repo" / "rudra" / "genfill" / "run.py", "#");
    write_text(d / "wan" / "transformer" / "config.json", "{}");
    write_text(d / "clip.mov", "x");
    std::filesystem::create_directories(d / "renders" / "SH010");
    QSettings st;
    st.setValue("genfill/repo", app::from_path(d / "repo"));
    st.setValue("genfill/python", "python");
    st.setValue("genfill/base", app::from_path(d / "wan"));
    st.setValue("genfill/search", false);   // this machine's own models must not stand in
    st.setValue("models/downloadRoot", app::from_path(d / "downloads"));
    app::MainWindow w(false);
    const QString master = app::from_path(d / "renders" / "SH010");
    QString why;
    EXPECT_FALSE(w.start_genfill_with(master, app::GenFillOptions{}, {}, {}, &why));
    EXPECT_TRUE(why.contains("open the shot")) << why.toStdString();
    app::GenFillOptions named;
    named.source = app::from_path(d / "clip.mov");
    named.condition = "aces";
    EXPECT_FALSE(w.start_genfill_with(master, named, {}, {}, &why));   // stops later: this computer has no AI fill model
    EXPECT_FALSE(why.contains("open the shot")) << why.toStdString();
    EXPECT_TRUE(app::genfill_only_model_missing(why)) << why.toStdString();
    EXPECT_FALSE(w.genfill_running());
    QSettings().clear();
}

TEST(Batch, NonAsciiFoldersSurviveTheQueueAndTheRequest) {
    // Review 28 Oct: paths go Qt <-> std::filesystem through UTF-16 (paths.hpp).
    const QString root = QString::fromStdString(aces_tmp("batch_utf").string()) + QStringLiteral("/Été 撮影");
    const auto in = app::to_path(root + "/in");
    std::filesystem::create_directories(in);
    for (const char* f : {"Ünï.1001.png", "Ünï.1002.png"}) write_text(in / app::to_path(QString::fromUtf8(f)), "x");
    const auto file = app::to_path(root + "/queue.json");
    app::DeliverChoice c;
    c.output = "sequence";
    std::vector<QString> ids;
    {
        app::BatchQueue q(file);
        ids = q.add(app::batch_shots_from({in}), c, root + "/out", 1001);
        ASSERT_EQ(ids.size(), 1u);
    }
    app::BatchQueue q(file);
    ASSERT_EQ(q.jobs().size(), 1u);
    EXPECT_EQ(q.jobs()[0].shot.title, QString::fromUtf8("Ünï"));
    const auto r = app::batch_request(*q.find(ids[0]));
    // The folder keeps its letters; the render's own name is ASCII (what a conform relinks).
    EXPECT_EQ(QDir::fromNativeSeparators(r["out"].toString()).toStdString(),
              QDir::fromNativeSeparators(root + "/out/_n_").toStdString());
    EXPECT_TRUE(r["sources"].toArray()[0].toString().endsWith(QString::fromUtf8("Ünï.1001.png")));
}

TEST(Batch, TheQueueKeepsItsJobsAndBuildsTheirRequests) {
    const auto d = aces_tmp("batch_queue");
    for (const char* f : {"SH010.1001.png", "SH010.1002.png", "clip.mov"}) write_text(d / "in" / f, "x");
    const auto file = d / "queue.json";
    app::DeliverChoice c;
    c.output = "movie";
    c.bits = 16;
    c.encoding = "pq";
    c.fps = 25;
    c.source = "analytic";   // the batch is the learned model's
    std::vector<QString> ids;
    {
        app::BatchQueue q(file);
        ids = q.add(app::batch_shots_from({d / "in"}), c, QString::fromStdString((d / "out").string()), 1001);
        ASSERT_EQ(ids.size(), 2u);
        EXPECT_EQ(q.jobs()[0].choice.source, "aces");
        q.find(ids[0])->status = "running";   // as if the app stopped mid-render
        q.save();
    }
    app::BatchQueue q(file);
    ASSERT_EQ(q.jobs().size(), 2u);
    EXPECT_EQ(q.jobs()[0].status, "pending");
    EXPECT_EQ(q.jobs()[0].note, "interrupted");
    const app::BatchJob& seq = *q.find(ids[0]);
    EXPECT_EQ(seq.shot.title, "SH010");
    EXPECT_EQ(seq.name, "SH010");
    // A sequence to a 16-bit PQ MOV at its frame rate, into a new folder per run.
    QString why;
    auto r = app::batch_request(seq, &why);
    ASSERT_FALSE(r.isEmpty()) << why.toStdString();
    EXPECT_EQ(r["log_formats"].toString(), "mov16");
    EXPECT_EQ(r["log"].toString(), "pq1000");
    EXPECT_EQ(r["exr"].toString(), "none");
    EXPECT_DOUBLE_EQ(r["fps"].toDouble(), 25.0);
    EXPECT_EQ(r["sources"].toArray().size(), 2);
    EXPECT_EQ(r["start"].toInt(), 1001);
    EXPECT_EQ(r["out"].toString().toStdString(), (d / "out" / "SH010").string());
    std::filesystem::create_directories(d / "out" / "SH010");
    // 1.5 final (the VFX layout): a second render of the shot is its next version, its files named after it
    EXPECT_EQ(app::batch_request(seq).value("out").toString().toStdString(), (d / "out" / "SH010_v002").string());
    EXPECT_EQ(app::batch_request(seq).value("name").toString(), "SH010_v002");
    // A movie keeps its own clock; a still of it is its first frame.
    const app::BatchJob& movie = *q.find(ids[1]);
    EXPECT_FALSE(app::batch_request(movie).contains("fps"));
    app::DeliverChoice still;
    still.image = "exr16";
    still.gamut = "acescg";
    q.apply({ids[1]}, still, {}, 1);
    r = app::batch_request(*q.find(ids[1]));
    EXPECT_EQ(r["exr"].toString(), "half");
    EXPECT_EQ(r["frames"].toArray(), QJsonArray{0});
    EXPECT_EQ(q.find(ids[1])->start, 1);
    EXPECT_EQ(app::batch_output_text(*q.find(ids[1])), "ACEScg EXR, half · first frame");
    {   // 1.5: the Batch folder moves the waiting shots only; a movie asked of one still says it renders an EXR
        const QString other = QString::fromStdString((d / "other").string());
        q.find(ids[0])->status = "done";
        EXPECT_EQ(q.set_render_dir(other), 1);
        EXPECT_EQ(q.find(ids[1])->render_dir, other);
        EXPECT_NE(q.find(ids[0])->render_dir, other);
        EXPECT_EQ(q.set_render_dir(other), 0);
        q.find(ids[0])->status = "pending";
        app::BatchJob one;
        one.shot.kind = "still";
        one.shot.sources = {d / "in" / "x.png"};
        one.choice.output = "movie";
        EXPECT_TRUE(app::batch_output_text(one).endsWith("(a movie needs a movie or a sequence)"))
            << app::batch_output_text(one).toStdString();
        EXPECT_TRUE(app::batch_request(one).isEmpty());   // no folder: refused
        app::DeliverChoice mov = still;
        mov.output = "movie";
        EXPECT_TRUE(app::batch_format_differs(still, mov));
        mov = still;
        mov.ai.steps = 12;   // not a file setting
        EXPECT_FALSE(app::batch_format_differs(still, mov));
    }
    {   // 1.3 (audit item 17): the Output size and the EXR compression survive the queue file
        app::DeliverChoice big = still;
        big.size = "uhd";
        big.exr_compression = "zips";
        q.apply({ids[1]}, big, {}, 1);
        q.save();
        app::BatchQueue again(file);
        const app::BatchJob* back = again.find(ids[1]);
        ASSERT_NE(back, nullptr);
        EXPECT_EQ(back->choice.size, "uhd");
        EXPECT_EQ(back->choice.exr_compression, "zips");
        const QJsonObject rr = app::batch_request(*back);
        EXPECT_EQ(rr["output_size"].toString(), "uhd");
        EXPECT_TRUE(rr["exr_zip"].toBool());
        EXPECT_EQ(rr["exr_zip_lines"].toInt(), 1);
        q.apply({ids[1]}, still, {}, 1);   // back to what the rest of this test expects
    }
    // Order, names, retry, removal.
    q.move(ids[1], -1);
    EXPECT_EQ(q.jobs()[0].id, ids[1]);
    q.rename(ids[1], "plate v2/final");
    EXPECT_EQ(q.find(ids[1])->name, "plate v2_final");
    q.find(ids[1])->status = "failed";
    q.retry({});
    EXPECT_EQ(q.find(ids[1])->status, "pending");
    q.remove({ids[0]});
    EXPECT_EQ(q.jobs().size(), 1u);
    // A missing source is refused before anything runs.
    std::filesystem::remove(d / "in" / "clip.mov");
    EXPECT_TRUE(app::batch_request(*q.find(ids[1]), &why).isEmpty());
    EXPECT_TRUE(why.startsWith("Missing")) << why.toStdString();
}

TEST(Batch, RendersEveryShotThroughTheLoadedModel) {
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    QSettings().clear();
    const auto root = aces_tmp("batch_run");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    for (const char* f : {"A.1001.png", "A.1002.png", "A.1003.png", "B.png"}) write_text(root / "in" / f, "x");
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    const auto log = root / "requests.jsonl";
    const auto cli = root / "rudra-native";
    write_text(cli, std::string(R"(#!/usr/bin/env python3
import json, os, sys
LOG = ")") + log.generic_string() + R"("
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 10.0})
for line in sys.stdin:
    r = json.loads(line)
    open(LOG, "a").write(line)
    if r.get("op") == "quit": break
    if r.get("op") == "master":
        if any("missing" in s for s in r["sources"]):
            say({"id": r["id"], "ok": False, "error": "Not a supported still or video.", "detail": r["sources"][0]}); continue
        os.makedirs(r["out"])
        n = len(r.get("frames") or r["sources"])
        for i in range(n):
            say({"id": r["id"], "progress": {"index": i + 1, "total": n, "source": "x", "exr": "f.exr", "ms": 10.0,
                                             "remaining_display_errors": 0}})
        say({"id": r["id"], "ok": True, "done": True, "cancelled": False, "frames": n, "maxcll": 1000.0, "maxfall": 120.0})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    // Nothing loaded: the batch waits for the model.
    QString why;
    EXPECT_FALSE(w.batch_start(&why));
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    w.run("source-aces");   // 1.5.2: only an ACES source starts on the learned model
    w.open_batch();   // 1.3: the Batch tab
    auto* page = static_cast<app::BatchPage*>(w.findChild<QWidget*>("batchPage"));
    ASSERT_NE(page, nullptr);
    w.findChild<QLineEdit*>("batchDir")->setText(QString::fromStdString((root / "out").string()));
    page->add_paths({QString::fromStdString((root / "in").string())});
    ASSERT_TRUE(wait_for([&] { return w.batch_queue().jobs().size() == 2u; }));   // 1.5 (#14): read on a worker
    // A shot whose file has gone fails on its own; the rest still render.
    w.batch_queue().add({app::BatchShot{"gone", "still", {root / "in" / "B.png"}}}, w.deliver_choice(),
                        QString::fromStdString((root / "out").string()), 1);
    auto& q = w.batch_queue();
    const_cast<app::BatchJob&>(q.jobs().back()).shot.sources = {root / "in" / "missing.png"};
    EXPECT_EQ(w.findChild<QTreeWidget*>("batchList")->topLevelItemCount(), 3);
    ASSERT_TRUE(w.findChild<QPushButton*>("batchStart")->isEnabled());
    w.findChild<QPushButton*>("batchStart")->click();
    EXPECT_FALSE(w.findChild<QPushButton*>("batchStart")->isEnabled());   // 1.5 (#14): the check runs on a worker
    ASSERT_TRUE(wait_for([&] { return !w.batch_running() && q.jobs()[0].status != "pending"; }));
    EXPECT_EQ(q.jobs()[0].status, "done");
    EXPECT_EQ(q.jobs()[1].status, "done");
    EXPECT_DOUBLE_EQ(q.jobs()[1].maxcll, 1000.0);   // the shot's light level, from the render
    {   // the shot's MaxCLL / MaxFALL, in the panel's Details (the dialog's column)
        auto* list = w.findChild<QTreeWidget*>("batchList");
        list->setCurrentItem(list->topLevelItem(1));
        EXPECT_TRUE(w.findChild<QLabel*>("batchInfo")->text().contains("MaxCLL / MaxFALL: 1000 / 120 nits"))
            << w.findChild<QLabel*>("batchInfo")->text().toStdString();
    }
    EXPECT_EQ(q.jobs()[2].status, "failed");
    EXPECT_TRUE(w.findChild<QLabel*>("batchStatus")->text().startsWith("Queue ended: 2 done, 0 waiting, 1 failed"))
        << w.findChild<QLabel*>("batchStatus")->text().toStdString();
    EXPECT_TRUE(q.jobs()[2].error.startsWith("Missing")) << q.jobs()[2].error.toStdString();
    EXPECT_TRUE(std::filesystem::is_directory(root / "out" / "A"));
    EXPECT_TRUE(std::filesystem::is_directory(root / "out" / "B"));
    EXPECT_TRUE(w.findChild<QLabel*>("batchSub")->text().startsWith("3 shot(s) · 0 waiting · 2 done"))
        << w.findChild<QLabel*>("batchSub")->text().toStdString();
    // Two master requests reached the engine: the sequence (a still: its first frame) and the still.
    std::ifstream in(log);
    std::string line;
    int masters = 0;
    while (std::getline(in, line)) masters += line.find("\"master\"") != std::string::npos;
    EXPECT_EQ(masters, 2);
    // The queue is on disk: a new window finds it.
    app::BatchQueue again(root / "queue.json");
    EXPECT_EQ(again.jobs().size(), 3u);
    EXPECT_EQ(again.jobs()[0].status, "done");
    QSettings().clear();
}

TEST(Batch, APictureThatLoadsLaterDoesNotReplaceTheSelectedShots) {
    QTemporaryDir root;
    ASSERT_TRUE(root.isValid());
    QSettings().clear();
    QSettings().setValue("firstRun/done", true);
    QSettings().setValue("batch/file", root.filePath("queue.json"));
    // One reader, so the pictures arrive in the list's order: the selected shot's, then the other's.
    auto* pool = QThreadPool::globalInstance();
    const int threads = pool->maxThreadCount();
    pool->waitForDone();
    pool->setMaxThreadCount(1);
    {
        app::MainWindow w(false);
        for (const auto& [name, colour] : {std::pair{"a", QColor(220, 0, 0)}, std::pair{"b", QColor(0, 0, 220)}}) {
            const QString file = root.filePath(QString::fromLatin1(name) + ".png");
            QImage img(64, 36, QImage::Format_RGB888);
            img.fill(colour);
            ASSERT_TRUE(img.save(file));
            w.batch_queue().add({app::BatchShot{name, "still", {std::filesystem::path(file.toStdString())}}}, w.deliver_choice(),
                                root.filePath("out"), 1);
        }
        w.open_batch();
        auto* page = w.batch_page();
        page->refresh();
        auto* list = page->findChild<QTreeWidget*>("batchList");
        ASSERT_EQ(list->topLevelItemCount(), 2);
        list->clearSelection();
        list->setCurrentItem(list->topLevelItem(0));
        list->topLevelItem(0)->setSelected(true);
        auto shown = [page] {
            const QImage i = page->findChild<QLabel*>("batchPanelThumb")->pixmap().toImage();
            return i.isNull() ? QColor() : i.pixelColor(i.rect().center());
        };
        auto icon_blue = [list](int row) {
            const QImage i = list->topLevelItem(row)->icon(0).pixmap(32, 18).toImage();
            return i.isNull() ? 0 : i.pixelColor(i.rect().center()).blue();
        };
        ASSERT_TRUE(wait_for([&] { return icon_blue(1) > 150; }));   // the other shot's picture is in
        EXPECT_GT(shown().red(), 150);
        EXPECT_LT(shown().blue(), 100);
    }
    pool->setMaxThreadCount(threads);
    QSettings().clear();
}

TEST(AppShell, AReleaseBuildKeepsTheRudraNamesAndSettings) {
#ifdef RUDRA_STUDIO_PREVIEW
    GTEST_SKIP() << "a preview build has its own names";
#endif
    const QString org = QCoreApplication::organizationName(), name = QCoreApplication::applicationName();
    const auto format = QSettings::defaultFormat();
    QSettings::setDefaultFormat(QSettings::NativeFormat);
    app::apply_app_identity();
    EXPECT_EQ(QCoreApplication::organizationName(), "FXTD Studios");
    EXPECT_EQ(QCoreApplication::applicationName(), "RUDRA");
    EXPECT_EQ(QSettings::defaultFormat(), QSettings::NativeFormat);
    QCoreApplication::setOrganizationName(org);
    QCoreApplication::setApplicationName(name);
    QSettings::setDefaultFormat(format);
}

// 1.3 (24 Nov 2026): EXR compression in Deliver: ZIP (the default since 1.2.6), ZIPS or none, to the
// learned engine and the analytic master; the ACES 2065-1 container stays uncompressed (ST 2065-4).
TEST(AppDeliver, TheExrCompressionGoesToTheEnginesAndAcesTakesItToo) {
    app::DeliverChoice c;
    c.source = "aces";
    c.output = "sequence";
    c.image = "exr32";
    c.gamut = "acescg";
    EXPECT_EQ(c.exr_compression, "zip");
    QJsonObject f = app::aces_deliver_format_fields(c);
    EXPECT_TRUE(f.value("exr_zip").toBool());
    EXPECT_FALSE(f.contains("exr_zip_lines"));
    EXPECT_FALSE(f.contains("exr_compression"));
    c.exr_compression = "zips";
    f = app::aces_deliver_format_fields(c);
    EXPECT_TRUE(f.value("exr_zip").toBool());
    EXPECT_EQ(f.value("exr_zip_lines").toInt(), 1);
    c.exr_compression = "none";
    EXPECT_FALSE(app::aces_deliver_format_fields(c).value("exr_zip").toBool());
    // 1.3.2 (28 Nov 2026): ACES 2065-1 takes it too (it is then not the ST 2065-4 container, and says so).
    c.exr_compression = "zips";
    c.gamut = "ap0";
    f = app::aces_deliver_format_fields(c);
    EXPECT_TRUE(f.value("exr_zip").toBool());
    EXPECT_EQ(f.value("exr_zip_lines").toInt(), 1);
    // Every other OpenEXR compression goes as exr_compression, ZIP's keys off.
    c.exr_compression = "dwaa";
    f = app::aces_deliver_format_fields(c);
    EXPECT_FALSE(f.value("exr_zip").toBool());
    EXPECT_EQ(f.value("exr_compression").toString(), "dwaa");
    // The kept EXR masters of a learned movie too.
    c.output = "movie";
    c.keep_exr = true;
    c.exr_compression = "piz";
    EXPECT_EQ(app::aces_deliver_format_fields(c).value("exr_compression").toString(), "piz");
    c.keep_exr = false;
    EXPECT_FALSE(app::aces_deliver_format_fields(c).contains("exr_compression"));
    c.output = "sequence";
    c.exr_compression = "lz4";   // not an OpenEXR compression: back to ZIP
    EXPECT_EQ(app::deliver_fit(c, true, false, false).exr_compression, "zip");
    c.exr_compression = "b44a";   // one this build may lack: kept only when it writes it
    EXPECT_EQ(app::deliver_fit(c, true, false, false).exr_compression,
              rudra::exr_compression_available(rudra::ExrCompression::B44a) ? "b44a" : "zip");

    QSettings().clear();
    {
        app::MainWindow w(false);
        auto* zc = w.findChild<QComboBox*>("deliverExrCompression");
        ASSERT_NE(zc, nullptr);
        int available = 0;   // every compression this build writes, ZIP first
        for (const rudra::ExrCompression ec : rudra::exr_compressions()) available += rudra::exr_compression_available(ec) ? 1 : 0;
        EXPECT_EQ(zc->count(), available);
        EXPECT_GE(zc->count(), 3);
        EXPECT_EQ(zc->itemData(0).toString(), "zip");
        EXPECT_EQ(w.deliver_choice().exr_compression, "zip");
        w.set_deliver("exr_compression", "zips");
        EXPECT_EQ(w.deliver_choice().exr_compression, "zips");
        EXPECT_EQ(QSettings().value("deliver/exrCompression").toString(), "zips");
        w.set_deliver("exr_compression", "lz4");   // refused
        EXPECT_EQ(w.deliver_choice().exr_compression, "zips");
        if (rudra::exr_compression_available(rudra::ExrCompression::Piz)) {   // 1.3.2
            w.set_deliver("exr_compression", "piz");
            EXPECT_EQ(w.deliver_choice().exr_compression, "piz");
            EXPECT_GE(zc->findData("dwab"), 0);
        }
    }
    // Before 1.3 the hidden deliver/exrZip decided: turned off, it reads as none.
    QSettings().clear();
    QSettings().setValue("deliver/exrZip", false);
    {
        app::MainWindow w(false);
        EXPECT_EQ(w.deliver_choice().exr_compression, "none");
    }
    QSettings().clear();
}

// The Batch tab (1.3, docs/PLAN_1_4_BATCH.md): the queue in a tab of its own, in place of the dialog.
TEST(Batch, TheGpuLaneWaitsForAnotherProgramAndAShotThatCannotFitFails) {
    // 1.5 (PLAN_1_4_BATCH step 2).
    EXPECT_FALSE(app::batch_gpu_should_wait(-1, -1));
    EXPECT_FALSE(app::batch_gpu_should_wait(10, 2000));
    EXPECT_TRUE(app::batch_gpu_should_wait(10, app::kBatchGpuWaitMb));
    EXPECT_TRUE(app::batch_gpu_should_wait(app::kBatchGpuWaitPct, 0));
    // nvidia-smi --query-compute-apps: RUDRA's own pids left out; "[N/A]" (Windows) counts 0.
    EXPECT_EQ(app::gpu_other_mb_from("100, 3000\n200, 5000\n300, 900\n", {100, 300}), 5000);
    EXPECT_EQ(app::gpu_other_mb_from("4242, [N/A]\n", {}), 0);
    EXPECT_EQ(app::gpu_other_mb_from("", {}), 0);
    EXPECT_EQ(app::gpu_other_mb_from("No devices were found", {}), -1);
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    QSettings().clear();
    const auto root = aces_tmp("batch_gpu_lane");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    std::filesystem::create_directories(root / "in");
    for (const char* f : {"A.png", "B.png"}) {
        QImage img(64, 32, QImage::Format_RGB888);
        img.fill(Qt::gray);
        ASSERT_TRUE(img.save(QString::fromStdString((root / "in" / f).string())));
    }
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/usr/bin/env python3
import json, os, sys
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 10.0})
for line in sys.stdin:
    r = json.loads(line)
    if r.get("op") == "quit": break
    if r.get("op") == "master":
        os.makedirs(r["out"])
        n = len(r.get("frames") or r["sources"])
        say({"id": r["id"], "ok": True, "done": True, "cancelled": False, "frames": n, "maxcll": 1000.0, "maxfall": 120.0})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    auto& q = w.batch_queue();
    app::DeliverChoice choice;
    choice.output = "still";
    choice.image = "exr16";
    const QString out = QString::fromStdString((root / "out").string());
    q.add({app::BatchShot{"A.png", "still", {root / "in" / "A.png"}}, app::BatchShot{"B.png", "still", {root / "in" / "B.png"}}},
          choice, out, 1);
    ASSERT_EQ(q.jobs().size(), 2u);
    auto& r = w.batch_runner();
    int busy_checks = 2;   // another program holds the GPU for the first two checks
    int checks = 0;
    r.gpu_load = [&]() -> std::pair<int, int> {
        ++checks;
        return busy_checks-- > 0 ? std::pair{95, 9000} : std::pair{0, 0};
    };
    r.gpu_wait_ms = 20;
    // A shot's disk need against its drive: B cannot fit.
    r.free_bytes = [&](const QString&) -> qint64 { return q.jobs()[0].status == "pending" ? qint64(1) << 40 : 0; };
    ASSERT_TRUE(w.batch_start());
    EXPECT_TRUE(r.waiting_for_gpu());
    EXPECT_EQ(q.jobs()[0].status, "pending");   // nothing sent to the engine while another program has the GPU
    ASSERT_TRUE(wait_for([&] { return !w.batch_running(); }));
    EXPECT_GE(checks, 3);
    EXPECT_FALSE(r.waiting_for_gpu());
    EXPECT_EQ(q.jobs()[0].status, "done");
    EXPECT_EQ(q.jobs()[1].status, "failed");
    EXPECT_TRUE(q.jobs()[1].error.startsWith("Not enough disk")) << q.jobs()[1].error.toStdString();
    // The two lanes (step 1): an export running the model has the GPU, so the shot waits for it, says
    // why, and the lane is given back when the batch ends.
    q.retry({});
    r.free_bytes = {};
    r.gpu_load = {};
    std::vector<bool> lane;
    int refusals = 1;
    r.gpu_lane = [&](bool claim) {
        lane.push_back(claim);
        return !claim || refusals-- <= 0;
    };
    ASSERT_TRUE(w.batch_start());
    EXPECT_TRUE(r.waiting_for_gpu());
    EXPECT_TRUE(r.wait_reason().contains("export")) << r.wait_reason().toStdString();
    ASSERT_TRUE(wait_for([&] { return !w.batch_running(); }));
    EXPECT_EQ(q.jobs()[1].status, "done");
    ASSERT_GE(lane.size(), 4u);
    EXPECT_TRUE(lane[0]);    // claimed, refused
    EXPECT_FALSE(lane[1]);   // given back while waiting
    EXPECT_TRUE(lane[2]);    // claimed
    EXPECT_FALSE(lane.back());   // given back at the end
    r.gpu_lane = {};
    // Stopping while waiting for the GPU ends the batch at once.
    q.find(q.jobs()[1].id)->status = "failed";
    q.retry({});
    r.free_bytes = {};
    r.gpu_load = [] { return std::pair{95, 9000}; };
    r.gpu_wait_ms = 60000;
    ASSERT_TRUE(w.batch_start());
    EXPECT_TRUE(r.waiting_for_gpu());
    r.stop_after_current();
    EXPECT_FALSE(w.batch_running());
    EXPECT_FALSE(r.waiting_for_gpu());
    EXPECT_EQ(q.jobs()[1].status, "pending");
    // 1.5 (#57): the app's check runs off the window's thread and answers later; the shot waits for the answer,
    // then for the GPU, then renders. Stopping while the answer is out ends the batch at once.
    r.gpu_load = {};
    r.gpu_wait_ms = 20;
    int asked = 0;
    r.gpu_load_async = [&](std::function<void(std::pair<int, int>)> done) {
        const bool busy = ++asked == 1;
        QTimer::singleShot(20, [done, busy] { done(busy ? std::pair{95, 9000} : std::pair{0, 0}); });
    };
    ASSERT_TRUE(w.batch_start());
    EXPECT_TRUE(r.checking_gpu());
    EXPECT_EQ(q.jobs()[1].status, "pending");
    ASSERT_TRUE(wait_for([&] { return !w.batch_running(); }));
    EXPECT_GE(asked, 2);
    EXPECT_FALSE(r.checking_gpu());
    EXPECT_EQ(q.jobs()[1].status, "done");
    q.retry({q.jobs()[1].id});
    ASSERT_TRUE(w.batch_start());
    ASSERT_TRUE(r.checking_gpu());
    r.stop_after_current();
    EXPECT_FALSE(w.batch_running());
    EXPECT_FALSE(r.checking_gpu());
    EXPECT_EQ(q.jobs()[1].status, "pending");
    r.gpu_load_async = {};
}

TEST(Batch, AModelExportWaitsWhileTheBatchHasTheGpu) {
    // 1.5 (PLAN_1_4_BATCH step 1): the exports' lane. A model export waits while the batch's GPU lane is
    // busy; an analytic-only export (CPU) does not.
    const auto root = aces_tmp("batch_lanes");
    write_text(root / "pkg" / "manifest.json", "{}");
    write_text(root / "grade.json", "{}");
    write_text(root / "clip.mov", "x");
    auto model = app::write_export_queue(root / "clip.mov", root / "out" / "clip_hdr10.mov", root / "pkg" / "manifest.json",
                                         "hdr10", root / "grade.json");
    auto analytic = app::write_export_queue(root / "clip.mov", root / "out" / "clip_pq.mov", {}, "hdr10", root / "grade.json");
    ASSERT_TRUE(model && analytic);
    EXPECT_TRUE(app::export_queue_uses_model(*model));
    EXPECT_FALSE(app::export_queue_uses_model(*analytic));
    EXPECT_FALSE(app::export_queue_uses_model(root / "nothing.queue.json"));
    app::VideoQueues vq;
    std::atomic<int> ended{0};
    vq.finished = [&](const std::filesystem::path&, const Result<int>&) { ++ended; };
    vq.gpu_lane_busy = true;
    vq.run({*analytic, "analytic"}, {});
    ASSERT_TRUE(wait_for([&] { return ended == 1 && !vq.running(); }));   // not held (it ends, with or without a video pipeline)
    vq.run({*model, "model"}, {});
    ASSERT_TRUE(wait_for([&] { return vq.held(); }));
    ASSERT_TRUE(vq.current().has_value());
    EXPECT_EQ(*vq.current(), *model);
    QTest::qWait(300);
    EXPECT_EQ(ended, 1);   // still waiting
    vq.run({*analytic, "waiting"}, {}, true);
    ASSERT_TRUE(vq.waiting(*analytic));
    EXPECT_TRUE(vq.cancel(*analytic));
    EXPECT_FALSE(vq.active(*analytic));
    EXPECT_FALSE(vq.cancel(*analytic));
    EXPECT_TRUE(vq.active(*model));
    EXPECT_TRUE(vq.held());
    vq.gpu_lane_busy = false;
    ASSERT_TRUE(wait_for([&] { return ended == 2 && !vq.running(); }));
    EXPECT_FALSE(vq.held());
    // Stop while it waits: it stays queued, as it was.
    vq.gpu_lane_busy = true;
    vq.run({*model, "model"}, {}, true);
    ASSERT_TRUE(wait_for([&] { return vq.held(); }));
    vq.stop();
    ASSERT_TRUE(wait_for([&] { return !vq.running(); }));
    EXPECT_TRUE(vq.waiting(*model));
    EXPECT_EQ(ended, 2);
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(AppVideo, LegacyMovieBatchReopensWithTheSameDecodedFramesAndHoldAsDirect) {
    if (!have_ffmpeg()) GTEST_SKIP() << "needs ffmpeg";
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    QSettings().clear();
    QSettings().setValue("batch/file", dir.filePath("batch.json"));
    QString id, why;
    {
        app::MainWindow w(false);
        w.open_source(QString::fromStdString(movie("h264_709.mp4").string()));
        w.set_steady_shots(false);
        w.findChild<QLineEdit*>("renderDir")->setText(dir.path());
        w.findChild<QLineEdit*>("renderName")->setText("plate");
        ASSERT_TRUE(w.queue_video_export("ffv1rgb16")) << last_log(w).toStdString();
        ASSERT_TRUE(wait_for([&] { return !w.video_queues().running(); }, 60000));
        ASSERT_TRUE(w.batch_add_current(&why, dir.path(), "ffv1rgb16")) << why.toStdString();
        auto& queue = w.batch_queue();
        id = queue.jobs().back().id;
        auto* j = queue.find(id);
        ASSERT_NE(j, nullptr);
        EXPECT_EQ(j->first, -1);
        EXPECT_FALSE(j->steady);
        auto grade = QJsonDocument::fromJson(j->request.toUtf8()).object();
        ASSERT_TRUE(grade.value("lossy_source").toBool());
        grade.remove("lossy_source");   // legacy H.264 job
        j->request = QString::fromUtf8(QJsonDocument(grade).toJson());
        queue.touch();
    }
    app::MainWindow w(false);
    w.set_steady_shots(true);   // must not change the job already on disk
    ASSERT_TRUE(w.batch_queue().find(id));
    ASSERT_TRUE(w.batch_runner().start(&why)) << why.toStdString();
    ASSERT_TRUE(wait_for([&] { return !w.batch_runner().running(); }, 60000));
    const auto* j = w.batch_queue().find(id);
    ASSERT_NE(j, nullptr);
    ASSERT_EQ(j->status, "done") << j->error.toStdString();
    const auto direct = std::filesystem::path(dir.filePath("plate.mkv").toStdU16String());
    const auto queued = std::filesystem::path(j->out.toStdU16String());
    ASSERT_NE(direct, queued);
    std::string hash;
    for (const auto& file : {direct, queued}) {
        std::ifstream sidecar(file.string() + ".json");
        ASSERT_TRUE(sidecar) << file;
        const auto report = json::parse(sidecar);
        EXPECT_EQ(report.at("lossy_source"), true);
        EXPECT_EQ(report.at("temporal_smoothing"), 0.0);
        auto decoded = run_tool({"ffmpeg", "-v", "error", "-i", file.string(), "-map", "0:v:0",
                                 "-pix_fmt", "rgb48le", "-f", "hash", "-"});
        ASSERT_TRUE(decoded) << decoded.error().message;
        ASSERT_TRUE(decoded->starts_with("SHA256="));
        if (hash.empty()) hash = *decoded;
        EXPECT_EQ(hash, *decoded);
    }
    QSettings().clear();
}

TEST(AppVideo, FolderTransferFallbackRequiresConsentBeforeQueueing) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    QSettings().clear();
    QSettings().setValue("batch/file", dir.filePath("batch.json"));
    app::MainWindow w(false);
    w.add_files({decode_dir() / "png8_rgb.png", decode_dir() / "png8_rgb.png"});
    w.set_deliver("source", "analytic");
    w.set_deliver("output", "movie");
    w.set_deliver("encoding", "hlg");
    ASSERT_EQ(w.deliver_effective().encoding, "pq");
    QString why;
    for (auto answer : {QMessageBox::Cancel, QMessageBox::Yes}) {
        QTimer::singleShot(0, &w, [answer] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            ASSERT_TRUE(box);
            EXPECT_TRUE(box->text().contains("HLG") && box->text().contains("PQ"));
            box->button(answer)->click();
        });
        EXPECT_EQ(w.batch_add_current(&why, dir.path()), answer == QMessageBox::Yes) << why.toStdString();
        ASSERT_EQ(w.batch_queue().jobs().size(), answer == QMessageBox::Yes ? 1u : 0u);
    }
    const auto& job = w.batch_queue().jobs().back();
    EXPECT_EQ(job.choice.encoding, "pq");
    EXPECT_TRUE(app::batch_output_text(job).contains("PQ"));
    EXPECT_EQ(w.deliver_choice().encoding, "hlg");
    QSettings().clear();
}

TEST(AppVideo, MissingTagsRequireConsentAndPreserveTheKnownRange) {
    VideoStreamInfo stream;
    stream.pix_fmt = "yuv420p";
    stream.color_range = "pc";
    stream.color_transfer = "bt709";
    VideoArgs args;
    for (auto answer : {QMessageBox::Cancel, QMessageBox::Yes}) {
        bool asked = false;
        QTimer::singleShot(0, qApp, [&, answer] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            ASSERT_TRUE(box);
            asked = true;
            EXPECT_EQ(box->defaultButton(), box->button(QMessageBox::Cancel));
            box->button(answer)->click();
        });
        EXPECT_EQ(app::confirm_movie_input(nullptr, stream, args), answer == QMessageBox::Yes);
        QCoreApplication::processEvents();
        EXPECT_TRUE(asked);
        EXPECT_EQ(args.input_range, "auto");
        EXPECT_EQ(args.input_transfer, "auto");
        EXPECT_EQ(args.input_matrix, answer == QMessageBox::Yes ? "bt709" : "auto");
        EXPECT_EQ(args.input_primaries, answer == QMessageBox::Yes ? "rec709" : "auto");
    }
}
#endif

TEST(Batch, ChangingAnExportSheetPresetReplacesTheFormatAndKeepsTheGrade) {
    app::BatchQueue queue(aces_tmp("batch-preset") / "jobs.json");
    app::DeliverChoice choice;
    choice.output = "movie";
    app::BatchShot shot;
    shot.kind = "movie";
    shot.sources = {"clip.mp4"};
    const auto ids = queue.add({shot}, choice, "out", 1001);
    auto* job = queue.find(ids.front());
    ASSERT_TRUE(job);
    job->analytic = true;
    job->steady = false;
    job->movie_format = "hlg";
    job->request = R"({"analytic":true,"lossy_source":false})";
    auto legacy = job->to_json();
    legacy.remove("steady");
    ASSERT_TRUE(app::BatchJob::from_json(legacy)->steady);
    auto outputs = app::batch_row_outputs(*job);
    ASSERT_EQ(outputs.size(), 4u);
    EXPECT_EQ(app::batch_row_output_index(*job, outputs), 2);
    queue.apply(ids, outputs[1].choice, {}, -1);
    app::BatchQueue reopened(queue.file());
    const auto* saved = reopened.find(ids.front());
    ASSERT_TRUE(saved);
    EXPECT_TRUE(saved->analytic);
    EXPECT_FALSE(saved->steady);
    EXPECT_EQ(saved->choice.source, "analytic");
    EXPECT_TRUE(saved->movie_format.isEmpty());
    EXPECT_EQ(app::batch_analytic_movie_format(saved->choice), "hdr10");
    EXPECT_EQ(saved->request, job->request);
}

TEST(Batch, QueuesFromRudra13AreReadNeverDroppedSilently) {
    // 1.5 (PLAN_1_4_BATCH step 1): the saved exports ("queue/entries") and a 1.3.0 batch queue file.
    const auto root = aces_tmp("batch_13");
    const auto here = root / std::filesystem::path(u8"r\u00e9sultats");   // a non-ASCII folder survives
    write_text(here / "a.hdr10.queue.json", "{}");
    write_text(root / "b.prores.queue.json", "{}");
    QStringList gone;
    const auto entries = app::batch_export_entries(
        {app::from_path(here / "a.hdr10.queue.json") + "\tclip.mov \u2192 HDR10, a.mov",
         app::from_path(root / "b.prores.queue.json") + "\tplate \u2192 ProRes 422 HQ",
         app::from_path(root / "gone.queue.json") + "\told \u2192 HLG", ""},
        &gone);
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[0].queue, here / "a.hdr10.queue.json");
    EXPECT_EQ(QString::fromStdString(entries[0].title), QString("clip.mov \u2192 HDR10, a.mov"));
    EXPECT_EQ(gone, QStringList{"old \u2192 HLG"});
    // A queue file as 1.3.0 wrote it: no Output size, EXR compression, Source display or range.
    const auto file = root / "batch_queue.json";
    write_text(root / "in" / "A.png", "x");
    write_text(file, std::string(R"({"version": 1, "jobs": [
      {"id": "j1", "title": "A.png", "kind": "still", "sources": [")") +
          // forward slashes: a Windows path's backslashes are JSON escapes (PR #109 review)
          QDir::fromNativeSeparators(app::from_path(root / "in" / "A.png")).toStdString() + R"("],
       "choice": {"output": "still", "image": "exr16", "gamut": "ap0", "encoding": "logc4", "pq_peak": 1000, "bits": 10,
                  "codec": "prores422hq", "keep_exr": false, "mattes": false, "brackets": false, "fps": 24, "ai_fill": false},
       "render_dir": "R:/renders", "name": "A", "start": 1001,
       "trims": {"strength": 0.8, "saturation": 1, "peak_nits": 0, "exposure_ev": 0, "contrast": 1},
       "timecode": "", "reel": "", "maxcll": 0, "maxfall": 0, "status": "running", "done": 3, "total": 10,
       "out": "R:/renders/A", "error": "", "note": ""}]})");
    app::BatchQueue q(file);
    EXPECT_TRUE(q.load_warning().isEmpty()) << q.load_warning().toStdString();
    ASSERT_EQ(q.jobs().size(), 1u);
    const app::BatchJob& j = q.jobs()[0];
    EXPECT_EQ(j.status, "pending");   // it was running when 1.3 stopped
    EXPECT_TRUE(j.note.startsWith("interrupted")) << j.note.toStdString();
    EXPECT_EQ(j.choice.size, "source");
    EXPECT_EQ(j.choice.exr_compression, "zip");
    EXPECT_EQ(j.source_display, "bt1886");
    EXPECT_EQ(j.first, -1);
    EXPECT_DOUBLE_EQ(j.strength, 0.8);
}

TEST(AppBatch, TheBatchTabTakesTheBodyAndGivesItBack) {
    QSettings().clear();
    const auto root = aces_tmp("batch_tab_show");
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    app::MainWindow w(false);
    auto* tab = w.findChild<QPushButton*>("tabBatch");
    ASSERT_NE(tab, nullptr);
    EXPECT_EQ(tab->text(), "Queue");   // 6 Dec 2026: Batch is Queue
    auto* stack = w.findChild<QStackedWidget*>("bodyStack");
    ASSERT_NE(stack, nullptr);
    EXPECT_EQ(stack->currentIndex(), 0);
    tab->click();
    ASSERT_NE(w.findChild<QWidget*>("batchPage"), nullptr);
    EXPECT_EQ(stack->currentWidget()->objectName(), "batchPage");
    w.findChild<QPushButton*>("tabRec")->click();
    EXPECT_EQ(stack->currentIndex(), 0);
    w.open_batch();   // Deliver > Batch queue… and Ctrl+Shift+B open the tab
    EXPECT_EQ(stack->currentWidget()->objectName(), "batchPage");
    EXPECT_EQ(w.findChild<QDialog*>("batchWindow"), nullptr);
    QSettings().clear();
}

// Every control the Batch queue dialog had has a place in the tab (the + menu, the panel, Details, the footer).
TEST(AppBatch, EveryControlOfTheOldDialogHasAHomeInTheTab) {
    QSettings().clear();
    const auto root = aces_tmp("batch_tab_controls");
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    write_text(root / "in" / "clip.mov", "x");
    write_text(root / "in" / "S.png", "x");
    app::MainWindow w(false);
    auto& q = w.batch_queue();
    const auto ids = q.add({app::BatchShot{"clip.mov", "movie", {root / "in" / "clip.mov"}},
                            app::BatchShot{"S", "still", {root / "in" / "S.png"}}},
                           w.deliver_choice(), QString::fromStdString((root / "out").string()), 1001);
    ASSERT_EQ(ids.size(), 2u);
    w.open_batch();
    auto* page = static_cast<app::BatchPage*>(w.findChild<QWidget*>("batchPage"));
    ASSERT_NE(page, nullptr);
    for (const char* a : {"batchAddFiles", "batchAddFolder", "batchAddCurrent", "batchImportEdl", "batchQueueWindow"})
        EXPECT_NE(w.findChild<QAction*>(a), nullptr) << a;
    for (const char* b : {"batchApply", "batchStart", "batchStopNow", "batchDetails", "batchBrowse"})
        EXPECT_NE(w.findChild<QPushButton*>(b), nullptr) << b;
    EXPECT_NE(w.findChild<QLineEdit*>("batchDir"), nullptr);
    auto* list = w.findChild<QTreeWidget*>("batchList");
    ASSERT_EQ(list->topLevelItemCount(), 2);
    // The movie's frames and name (the dialog's Range and Name columns), in Details.
    list->setCurrentItem(list->topLevelItem(0));
    auto* range = w.findChild<QLineEdit*>("batchRange");
    range->setText("120-480");
    emit range->editingFinished();
    EXPECT_EQ(q.find(ids[0])->first, 120);
    EXPECT_EQ(q.find(ids[0])->last, 480);
    auto* name = w.findChild<QLineEdit*>("batchName");
    name->setText("SH010_v2");
    emit name->editingFinished();
    EXPECT_EQ(q.find(ids[0])->name, "SH010_v2");
    // The AI fill switch acts on the selected shot only (the dialog's AI fill on / off).
    auto* ai = w.findChild<QCheckBox*>("batchAi");
    ASSERT_NE(ai, nullptr);
    const bool before = q.find(ids[1])->choice.ai_fill;
    ai->setChecked(!ai->isChecked());
    EXPECT_EQ(q.find(ids[0])->choice.ai_fill, ai->isChecked());
    EXPECT_EQ(q.find(ids[1])->choice.ai_fill, before);
    // Needs attention: a failed shot; Done: the finished ones.
    q.find(ids[1])->status = "failed";
    q.touch();
    page->set_filter("attention");
    EXPECT_TRUE(list->topLevelItem(0)->isHidden());
    EXPECT_FALSE(list->topLevelItem(1)->isHidden());
    EXPECT_EQ(list->topLevelItem(1)->text(2), "Failed");   // 1.5 final: the status after the output picker
    page->set_filter("all");
    EXPECT_FALSE(list->topLevelItem(0)->isHidden());
    // Retry and Remove (the right-click menu, Delete) act on the queue the list shows.
    q.retry({ids[1]});
    EXPECT_EQ(q.find(ids[1])->status, "pending");
    q.remove({ids[1]});
    EXPECT_EQ(list->topLevelItemCount(), 1);
    QSettings().clear();
}

// ---------------------------------------------------------------------------
// The colorist's route (28 Oct 2026): scopes and readouts of the learned
// ACES 2.0 frame, the trims in the viewer, Deliver and the batch, and the
// timecode and reel a render carries.
// ---------------------------------------------------------------------------

// 9 Nov 2026: the steer away from the learned route on a non-ACES source follows the Source
// panel's curve; it is only shown while the learned route runs (no engine here: hidden).
TEST(Colorist, TheCurveSteerFollowsTheSourceCurve) {
    QSettings().clear();
    app::MainWindow w(false);
    auto* note = w.findChild<QLabel*>("acesCurveNote");
    auto* dnote = w.findChild<QLabel*>("deliverCurveNote");
    ASSERT_TRUE(note && dnote);
    EXPECT_TRUE(w.aces_curve_mismatch());   // the default curve is BT.1886
    EXPECT_TRUE(w.aces_curve_note().contains("BT.1886"));
    EXPECT_TRUE(w.aces_curve_note().contains("Deliver > Source > Analytic"));
    EXPECT_TRUE(note->isHidden() && dnote->isHidden());   // the learned route is not running
    w.run("source-aces");
    EXPECT_FALSE(w.aces_curve_mismatch());
    w.run("source-hable");
    EXPECT_TRUE(w.aces_curve_mismatch());
    EXPECT_TRUE(w.aces_curve_note().contains("Filmic"));
    w.run("source-bt1886");
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(Colorist, TheLearnedRouteIsMeasuredTrimmedAndStamped) {
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    QSettings().clear();
    const auto root = aces_tmp("colorist");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    std::filesystem::create_directories(root / "frames");
    for (const char* f : {"SH010.1001.png", "SH010.1002.png"}) {
        QImage img(4, 2, QImage::Format_RGB888);
        img.fill(QColor(250, 240, 230));
        ASSERT_TRUE(img.save(QString::fromStdString((root / "frames" / f).string())));
    }
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    const auto log = root / "requests.jsonl";
    const auto cli = root / "rudra-native";
    write_text(cli, std::string(R"(#!/usr/bin/env python3
import json, os, struct, sys
LOG = ")") + log.generic_string() + R"("
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 10.0})
for line in sys.stdin:
    r = json.loads(line)
    open(LOG, "a").write(line)
    if r.get("op") == "quit": break
    if r.get("op") == "preview":
        for k, v in (("model_out", 6.0), ("baseline_out", 1.0)):
            if k in r: open(r[k], "wb").write(struct.pack("<24f", *([v] * 24)))
        say({"id": r["id"], "ok": True, "width": 4, "height": 2, "bits": 8, "ms": 5.0, "reconstructed_fraction": 0.5,
             "peak": 6.0, "peak_plain": 1.0, "remaining_display_errors": 0, "new_negative_luminance": 0})
    elif r.get("op") == "master":
        os.makedirs(r["out"])
        say({"id": r["id"], "ok": True, "done": True, "cancelled": False, "frames": 1})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    EXPECT_TRUE(w.findChild<QWidget*>("acesTrimsCard")->isHidden());   // nothing to trim yet
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    w.run("source-aces");   // 1.5.2: only an ACES source starts on the learned model
    w.open_source(QString::fromStdString((root / "frames").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 0; })) << w.problem().toStdString();
    // The readouts and scopes are the learned frame's, in nits.
    ASSERT_TRUE(wait_for([&] { return w.measurement() != nullptr; }));
    EXPECT_GT(w.measurement()->measured.metrics.maxcll, 1000);   // 6 x diffuse white in ACEScg ~ 1200 nits
    EXPECT_FALSE(w.findChild<QWidget*>("acesTrimsCard")->isHidden());
    // 9 Nov 2026: the source's curve is not ACES (the default is BT.1886): the card and the
    // Deliver page steer to the analytic route; set to ACES, they stop.
    {
        auto* note = w.findChild<QLabel*>("acesCurveNote");
        auto* dnote = w.findChild<QLabel*>("deliverCurveNote");
        ASSERT_TRUE(note && dnote);
        // 1.5.2: a source that is not ACES goes to the analytic route, on screen and in Deliver, and back
        w.run("source-bt1886");
        EXPECT_TRUE(w.aces_curve_mismatch());
        EXPECT_EQ(w.deliver_choice().source, "analytic");
        EXPECT_TRUE(note->isHidden());
        EXPECT_TRUE(dnote->isHidden());
        w.run("source-aces");
        EXPECT_EQ(w.deliver_choice().source, "aces");
        w.run("source-bt1886");
        w.set_deliver("source", "aces");   // chosen for this shot: both follow, and the steer shows
        EXPECT_FALSE(note->isHidden());
        EXPECT_TRUE(note->text().contains("BT.1886") && note->text().contains("Analytic"));
        w.set_deliver("source", "aces");
        EXPECT_FALSE(dnote->isHidden());
        auto* use = w.findChild<QPushButton*>("deliverUseAnalytic");   // 1.2.6: checklist item 4
        ASSERT_NE(use, nullptr);
        EXPECT_FALSE(use->isHidden());
        w.run("source-aces");
        EXPECT_FALSE(w.aces_curve_mismatch());
        EXPECT_TRUE(note->isHidden());
        EXPECT_TRUE(dnote->isHidden());
        EXPECT_TRUE(use->isHidden());
        w.run("source-bt1886");
        EXPECT_FALSE(note->isHidden());
        w.set_deliver("source", "aces");   // Deliver re-reads the curve
        EXPECT_FALSE(use->isHidden());
        use->click();
        EXPECT_EQ(w.deliver_choice().source, "analytic");
        EXPECT_TRUE(use->isHidden());
        w.set_deliver("source", "aces");
    }
    auto lines = [&](const char* op) {
        std::vector<json> out;
        std::ifstream in(log);
        std::string line;
        while (std::getline(in, line))
            if (line.find(std::string("\"") + op + "\"") != std::string::npos) out.push_back(json::parse(line));
        return out;
    };
    EXPECT_FALSE(lines("preview").back().contains("trims"));   // the model's own master by default
    // Trims: the frame is asked for again with them; the sliders show them.
    rudra::aces_v2::AcesTrims t;
    t.strength = 0.8;
    t.saturation = 1.2;
    t.peak_nits = 1000;
    w.set_aces_trims(t);
    ASSERT_TRUE(wait_for([&] { return lines("preview").back().contains("trims"); }));
    EXPECT_DOUBLE_EQ(lines("preview").back()["trims"]["peak_nits"].get<double>(), 1000.0);
    EXPECT_EQ(w.findChild<QLabel*>("acesPeakVal")->text(), "1000");
    EXPECT_EQ(w.findChild<QSlider*>("acesStrength")->value(), 80);
    w.findChild<QSlider*>("acesPeak")->setValue(w.findChild<QSlider*>("acesPeak")->maximum());
    EXPECT_EQ(w.aces_trims().peak_nits, 0.0);   // far right: no limit
    w.set_aces_trims(t);
    EXPECT_DOUBLE_EQ(QSettings().value("aces/trimStrength").toDouble(), 0.8);
    // Deliver: the trims, a typed start timecode (a still of frame 2 of the sequence is start + 1) and the reel.
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString((root / "renders").string()));
    w.findChild<QLineEdit*>("renderTimecode")->setText("01:00:00:00");
    w.findChild<QLineEdit*>("renderReel")->setText("A001");
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 1; }));
    QString why;
    auto req = w.aces_deliver_request(&why);
    ASSERT_FALSE(req.isEmpty()) << why.toStdString();
    EXPECT_DOUBLE_EQ(req["trims"].toObject()["strength"].toDouble(), 0.8);
    EXPECT_EQ(req["timecode"].toString(), "01:00:00:01");
    EXPECT_EQ(req["reel"].toString(), "A001");
    w.findChild<QLineEdit*>("renderTimecode")->setText("1:00");
    EXPECT_TRUE(w.aces_deliver_request(&why).isEmpty());
    EXPECT_TRUE(why.contains("HH:MM:SS:FF")) << why.toStdString();
    w.findChild<QLineEdit*>("renderTimecode")->setText("01:00:00:00");
    {   // 1.5: Ctrl+B (no folder given) renders to the Batch tab's folder when one was chosen there
        const QString batch_dir = QString::fromStdString((root / "batch_renders").string());
        QSettings().setValue("batch/renderDir", batch_dir);
        ASSERT_TRUE(w.batch_add_current(&why)) << why.toStdString();
        EXPECT_EQ(w.batch_queue().jobs().back().render_dir, batch_dir);
        QSettings().remove("batch/renderDir");
        w.batch_queue().remove({w.batch_queue().jobs().back().id});
    }
    // The batch takes the trims, timecode and reel with the shot, and keeps them on disk.
    ASSERT_TRUE(w.batch_add_current(&why)) << why.toStdString();
    const auto& job = w.batch_queue().jobs().back();
    EXPECT_DOUBLE_EQ(job.peak_nits, 1000.0);
    EXPECT_EQ(job.timecode, "01:00:00:00");
    EXPECT_TRUE(app::batch_output_text(job).endsWith("trimmed")) << app::batch_output_text(job).toStdString();
    const auto breq = app::batch_request(job);
    EXPECT_DOUBLE_EQ(breq["trims"].toObject()["saturation"].toDouble(), 1.2);
    EXPECT_EQ(breq["reel"].toString(), "A001");
    app::BatchQueue again(root / "queue.json");
    EXPECT_DOUBLE_EQ(again.jobs().back().strength, 0.8);
    EXPECT_EQ(again.jobs().back().reel, "A001");
    // Reset: the model's own master again.
    w.findChild<QPushButton*>("acesTrimsReset")->click();
    EXPECT_TRUE(w.aces_trims().identity());
    QSettings().clear();
}
#endif

// ---------------------------------------------------------------------------
// The EDL into the batch (28 Oct 2026, edl.hpp): only the frames each edit
// uses, with handles, matched by clip name, reel and timecode.
// ---------------------------------------------------------------------------

namespace {
const char* kEdl = R"(TITLE: REEL_ONE
FCM: NON-DROP FRAME

001  A001C003 V     C        01:00:01:00 01:00:02:00 00:00:00:00 00:00:01:00
* FROM CLIP NAME: A001C003.mov
002  AX       AA    C        01:00:00:00 01:00:01:00 00:00:01:00 00:00:02:00
003  BL       V     C        00:00:00:00 00:00:00:12 00:00:02:00 00:00:02:12
004  B002     V     D    012 10:00:00:06 10:00:00:18 00:00:02:12 00:00:03:00
005  ZZZ      V     C        01:00:00:00 01:00:00:10 00:00:03:00 00:00:03:10
006  A001C003 V     C        02:00:00:00 02:00:00:10 00:00:03:10 00:00:03:20
* FROM CLIP NAME: A001C003.mov
)";
}  // namespace

TEST(Edl, ParsesEventsAndMatchesThemToMovies) {
    QString title;
    const auto ev = app::parse_edl(kEdl, &title);
    EXPECT_EQ(title, "REEL_ONE");
    ASSERT_EQ(ev.size(), 6u);
    EXPECT_EQ(ev[0].clip_name, "A001C003.mov");
    EXPECT_FALSE(ev[1].video());                 // audio only
    EXPECT_EQ(ev[3].transition, "D 012");
    EXPECT_EQ(ev[3].src_in, "10:00:00:06");
    std::vector<app::EdlMedia> media(2);
    media[0].path = "/m/A001C003.mov";
    media[0].start_tc = "01:00:00:00";
    media[0].fps = 24;
    media[0].frames = 24 * 5;
    media[1].path = "/m/day2_B002.mov";
    media[1].reel = "B002";                      // its reel tag
    media[1].start_tc = "10:00:00:00";
    media[1].fps = 25;
    media[1].frames = 50;
    const auto m = app::edl_match(ev, media, 4);
    ASSERT_EQ(m.shots.size(), 2u);
    EXPECT_EQ(m.shots[0].name, "001_A001C003");
    EXPECT_EQ(m.shots[0].first, 24 - 4);         // 01:00:01:00 is frame 24; 4 handles
    EXPECT_EQ(m.shots[0].last, 47 + 4);          // the out point is exclusive
    EXPECT_EQ(m.shots[1].shot.title, "day2_B002.mov");
    EXPECT_EQ(m.shots[1].first, 2);              // frame 6 minus 4 handles
    EXPECT_EQ(m.shots[1].last, 21);
    ASSERT_EQ(m.unmatched.size(), 2);            // ZZZ (no movie) and 006 (outside the movie's timecode)
    EXPECT_TRUE(m.unmatched[0].startsWith("005 ZZZ: no movie"));
    EXPECT_TRUE(m.unmatched[1].contains("does not hold this timecode"));
    // Handles stop at the movie's ends.
    EXPECT_EQ(app::edl_match(ev, media, 100).shots[1].first, 0);
    EXPECT_EQ(app::edl_match(ev, media, 100).shots[1].last, 49);
}

TEST(Edl, AnEdlBecomesBatchShotsOfOnlyTheirFrames) {
    if (QStandardPaths::findExecutable("ffmpeg").isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
        GTEST_SKIP() << "ffmpeg and ffprobe are not on the PATH";
    QSettings().clear();
    const auto root = aces_tmp("edl_import");
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    std::filesystem::create_directories(root / "media" / "day1");
    const auto movie = root / "media" / "day1" / "A001C003.mov";
    const std::string cmd = "ffmpeg -v error -y -f lavfi -i testsrc2=s=64x36:r=24:d=5 -pix_fmt yuv420p -c:v libx264 "
                            "-timecode 01:00:00:00 \"" + movie.string() + "\"";
    ASSERT_EQ(std::system(cmd.c_str()), 0);
    write_text(root / "cut.edl", kEdl);
    app::MainWindow w(false);
    w.set_deliver("output", "still");   // a still choice renders a range as frames
    QString report;
    const int n = w.batch_import_edl(QString::fromStdString((root / "cut.edl").string()),
                                     QString::fromStdString((root / "media").string()), 12,
                                     QString::fromStdString((root / "out").string()), &report);
    EXPECT_EQ(n, 1) << report.toStdString();   // 001 only: B002 and ZZZ have no movie here, 006 is outside its timecode
    const auto& jobs = w.batch_queue().jobs();
    ASSERT_GE(jobs.size(), 1u);
    const auto& j = jobs.front();
    EXPECT_EQ(j.name, "001_A001C003");
    EXPECT_EQ(j.first, 12);
    EXPECT_EQ(j.last, 59);
    EXPECT_EQ(j.choice.output, "sequence");
    const auto req = app::batch_request(j);
    EXPECT_EQ(req["range"].toArray(), (QJsonArray{12, 59}));
    EXPECT_FALSE(req.contains("timecode"));   // the movie's own timecode follows each frame
    EXPECT_TRUE(report.contains("not matched")) << report.toStdString();
    // The range is editable, and only for movies.
    EXPECT_TRUE(w.batch_queue().set_range(j.id, 0, 10));
    EXPECT_FALSE(w.batch_queue().set_range(j.id, 10, 0));
    EXPECT_TRUE(w.batch_queue().set_range(j.id, -1, -1));
    EXPECT_FALSE(app::batch_request(w.batch_queue().jobs().front()).contains("range"));
    QSettings().clear();
}

TEST(Edl, RetimesAndShortHandlesAreSaidAndTheRecordTimecodeKept) {
    // Review 28 Oct: an M2 speed change renders the source frames it uses; handles
    // the movie cannot give are reported, not silently cut; the record timecode is kept.
    const char* edl = R"(TITLE: RETIME
007  A001C003 V     C        01:00:00:05 01:00:00:15 00:01:00:00 00:01:01:00
M2   A001C003       048.0    01:00:00:05
* FROM CLIP NAME: A001C003.mov
)";
    const auto ev = app::parse_edl(edl);
    ASSERT_EQ(ev.size(), 1u);
    EXPECT_DOUBLE_EQ(ev[0].speed, 48.0);
    std::vector<app::EdlMedia> media(1);
    media[0].path = "/m/A001C003.mov";
    media[0].start_tc = "01:00:00:00";
    media[0].fps = 24;
    media[0].frames = 120;
    const auto m = app::edl_match(ev, media, 12);
    ASSERT_EQ(m.shots.size(), 1u);
    const auto& s = m.shots[0];
    // One record second at 200 %: 48 source frames from frame 5, handles 12 (only 5 at the head).
    EXPECT_EQ(s.first, 0);
    EXPECT_EQ(s.last, 5 + 48 - 1 + 12);
    EXPECT_EQ(s.rec_in, "00:01:00:00");
    ASSERT_EQ(s.warnings.size(), 2);
    EXPECT_TRUE(s.warnings[0].contains("speed 200%")) << s.warnings[0].toStdString();
    EXPECT_TRUE(s.warnings[1].contains("5 head, 12 tail")) << s.warnings[1].toStdString();
    EXPECT_EQ(m.warnings.size(), 2);
}

#ifdef RUDRA_HAVE_STILL_DECODE
// Monitoring, reference stills and the playback proxy on the learned route (28 Oct 2026).
TEST(Colorist, MonitorStillsAndProxy) {
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    QSettings().clear();
    QSettings().setValue("aces/monitor", "scene");   // HDR 1000 is the default: start from Scene
    QSettings().setValue("aces/monitorHdr1000Default", true);
    const auto root = aces_tmp("monitor");
    QSettings().setValue("cache/diskDir", QString::fromStdString((root / "diskcache").string()));   // 1.5
    app::DiskFrameCache::instance().set_root(QString::fromStdString((root / "diskcache").string()));
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    std::filesystem::create_directories(root / "frames");
    for (const char* f : {"a.png", "b.png", "c.png"}) {
        QImage img(4, 2, QImage::Format_RGB888);
        img.fill(QColor(250, 240, 230));
        ASSERT_TRUE(img.save(QString::fromStdString((root / "frames" / f).string())));
    }
    const auto log = root / "requests.jsonl";
    const auto cli = root / "rudra-native";
    write_text(cli, std::string(R"(#!/usr/bin/env python3
import json, os, struct, sys
LOG = ")") + log.generic_string() + R"("
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 10.0})
for line in sys.stdin:
    r = json.loads(line)
    open(LOG, "a").write(line)
    if r.get("op") == "quit": break
    if r.get("op") == "preview":
        v = 3.0 if r.get("display") == "hdr1000" else 2.0
        for k, x in (("model_out", v), ("baseline_out", 1.0)):
            if k in r: open(r[k], "wb").write(struct.pack("<24f", *([x] * 24)))
        if "codes_out" in r: open(r["codes_out"], "wb").write(struct.pack("<8f", *([1.0] * 4 + [0.5] * 4)))
        say({"id": r["id"], "ok": True, "width": 4, "height": 2, "bits": 8, "ms": 5.0, "reconstructed_fraction": 0.5,
             "peak": v, "peak_plain": 1.0, "remaining_display_errors": 0, "new_negative_luminance": 0})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    w.run("source-aces");   // 1.5.2: only an ACES source starts on the learned model
    w.open_source(QString::fromStdString((root / "frames").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 0; })) << w.problem().toStdString();
    auto previews = [&] {
        std::vector<json> out;
        std::ifstream in(log);
        std::string line;
        while (std::getline(in, line))
            if (line.find("\"preview\"") != std::string::npos) out.push_back(json::parse(line));
        return out;
    };
    // The Invented layer's codes come with every frame.
    EXPECT_TRUE(previews().back().contains("codes_out"));
    ASSERT_EQ(w.aces_codes().size(), 8u);
    EXPECT_FLOAT_EQ(w.aces_codes()[0], 1.0f);
    // Review 28 Oct: on the learned route the analytic controls are locked and say so;
    // the input is read as BT.1886, or re-encoded from sRGB when the master was made for it.
    EXPECT_FALSE(w.findChild<QSlider*>("exposure")->isEnabled());
    EXPECT_FALSE(w.findChild<QSlider*>("strength")->isEnabled());
    EXPECT_TRUE(w.findChild<QSlider*>("peak")->isEnabled());   // the scene monitor's view peak
    EXPECT_FALSE(w.findChild<QLabel*>("routeNoteRec")->isHidden());
    EXPECT_TRUE(w.findChild<QLabel*>("pipeIn")->text().contains("BT.1886")) << w.findChild<QLabel*>("pipeIn")->text().toStdString();
    EXPECT_FALSE(previews().back().contains("source_display"));
    w.set_aces_source_display("srgb");
    ASSERT_TRUE(wait_for([&] { return previews().back().value("source_display", "") == "srgb" && w.aces_shown() == 0; }));
    EXPECT_TRUE(w.findChild<QLabel*>("pipeIn")->text().contains("sRGB display"));
    EXPECT_EQ(QSettings().value("aces/sourceDisplay").toString(), "srgb");
    w.set_aces_source_display("bt1886");
    // Monitor: the ACES 2.0 HDR output, the view peak at 1000 nits; kept between runs.
    EXPECT_EQ(w.aces_monitor(), "scene");
    w.run("monitor-hdr1000");
    ASSERT_TRUE(wait_for([&] { return previews().back().value("display", "") == "hdr1000" && w.aces_shown() == 0; }));
    EXPECT_NEAR(w.session().display_nits(), 1000.0, 60.0);
    EXPECT_TRUE(w.action("monitor-hdr1000")->isChecked());
    EXPECT_EQ(QSettings().value("aces/monitor").toString(), "hdr1000");
    EXPECT_EQ(find<app::Seg>(w, "acesMonitor")->on(), "hdr1000");
    ASSERT_TRUE(wait_for([&] { return w.measurement() && w.measurement()->measured.metrics.maxcll > 500; }));
    EXPECT_FALSE(w.findChild<QSlider*>("peak")->isEnabled());   // locked to the monitor's 1000 nits
    // 1.2.6: Scene and HDR 1000 only; an old "sdr100" is HDR 1000.
    EXPECT_EQ(find<app::Seg>(w, "acesMonitor")->button("sdr100"), nullptr);
    EXPECT_EQ(w.action("monitor-sdr100"), nullptr);
    w.set_aces_monitor("sdr100");
    EXPECT_EQ(w.aces_monitor(), "hdr1000");
    w.set_aces_monitor("scene");
    ASSERT_TRUE(wait_for([&] { return !previews().back().contains("display"); }));
    // A reference still: grabbed, then compared in the baseline's place on the next frame.
    EXPECT_FALSE(w.findChild<QPushButton*>("refCompare")->isEnabled());
    w.run("still-grab");
    EXPECT_EQ(w.reference_count(), 1);
    EXPECT_TRUE(w.findChild<QComboBox*>("refStills")->currentText().contains("a.png")) << w.findChild<QComboBox*>("refStills")->currentText().toStdString();
    w.run("still-compare");
    EXPECT_TRUE(w.reference_compare());
    EXPECT_TRUE(w.action("still-compare")->isChecked());
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 1; }));
    EXPECT_TRUE(w.reference_shown());
    EXPECT_FALSE(w.findChild<QLabel*>("refNote")->isHidden());
    w.run("still-compare");
    EXPECT_FALSE(w.reference_compare());
    // Playing at a proxy size: the model runs on the smaller frame while playing.
    w.run("playback-side-640");
    w.run("first");
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 0; }));
    w.run("play");
    ASSERT_TRUE(wait_for([&] {
        for (const auto& p : previews())
            if (p.value("max_side", 0) == 640) return true;
        return false;
    }));
    // Playback can already be clocked when the last gap is filled. Pressing
    // Play again in that state would pause the cached run.
    ASSERT_TRUE(wait_for([&] { return !w.aces_playing(); }));
    if (w.aces_cached_frames() < 3 && !w.aces_realtime_playing()) w.run("play");
    // The last proxy triggers a full-resolution pause request. Let that
    // request finish before counting any new work during cached playback.
    ASSERT_TRUE(wait_for([&] { return w.aces_cached_frames() == 3 && !w.aces_playing() && !w.aces_preview_pending(); }));
    const auto asked = previews().size();
    if (!w.aces_realtime_playing()) w.run("play");
    EXPECT_TRUE(w.aces_realtime_playing());
    QTest::qWait(150);
    EXPECT_EQ(previews().size(), asked);   // nothing asked of the model while it plays from the cache
    w.run("play");
    EXPECT_FALSE(w.aces_realtime_playing());
    // A trim changes what the screen shows: the cache no longer counts.
    aces_v2::AcesTrims t;
    t.strength = 0.7;
    w.set_aces_trims(t);
    EXPECT_EQ(w.aces_cached_frames(), 0);
    // 1.5: the disk cache. The trim set back, the frames are there again: real time at once, nothing rendered.
    app::DiskFrameCache::instance().flush();
    w.set_aces_trims({});
    QTest::qWait(400);   // a prefetch the trim started, if any, ends
    const auto asked_back = previews().size();
    w.run("play");
    EXPECT_TRUE(w.aces_realtime_playing());
    QTest::qWait(150);
    EXPECT_EQ(previews().size(), asked_back);
    w.run("play");
    EXPECT_FALSE(w.aces_realtime_playing());
    // RAM too small for one frame: it still plays in real time, streaming from disk.
    QSettings().setValue("aces/playCacheMB", 1);
    QTest::qWait(400);   // the paused frame's full-size render, after the stop
    const auto asked_stream = previews().size();
    w.run("play");
    EXPECT_TRUE(w.aces_realtime_playing());
    const int from = w.aces_shown();
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() != from; }, 5000));
    EXPECT_EQ(previews().size(), asked_stream);   // still nothing asked of the model (paused, it renders full size again)
    w.run("play");
    app::DiskFrameCache::instance().clear();
    QSettings().clear();
    app::DiskFrameCache::instance().set_root(QString());
}
#endif

// The Render card's File path, as Nuke's Write takes it (29 Oct 2026).
TEST(Deliver, TheFilePathIsNukeStyle) {
    auto p = app::parse_render_path("D:/Renders/SH010/SH010_hdr.####.exr");
    EXPECT_EQ(p.dir, "D:/Renders/SH010");
    EXPECT_EQ(p.name, "SH010_hdr");
    EXPECT_EQ(p.padding, 4);
    EXPECT_EQ(p.separator, ".");
    EXPECT_EQ(p.ext, "exr");
    p = app::parse_render_path("/r/plate_%06d.dpx");
    EXPECT_EQ(p.name, "plate");
    EXPECT_EQ(p.separator, "_");
    EXPECT_EQ(p.padding, 6);
    EXPECT_EQ(app::parse_render_path("/r/SH010_hdr.mov").padding, 0);
    EXPECT_EQ(app::parse_render_path("/r/SH010_hdr.mov").name, "SH010_hdr");
    app::RenderPath q{"/r", "SH020", "exr", 4, "."};
    EXPECT_EQ(app::compose_render_path(q), QDir::toNativeSeparators("/r/SH020.####.exr"));
    EXPECT_EQ(app::parse_render_path(app::compose_render_path(q)), q);
    QSettings().clear();
    app::MainWindow w(false);
    const auto root = aces_tmp("render_path");
    auto* file = w.findChild<QLineEdit*>("renderFile");
    ASSERT_NE(file, nullptr);
    EXPECT_TRUE(w.findChild<QLineEdit*>("renderDir")->isHidden());   // the path replaces the folder and name fields
    file->setText(QString::fromStdString((root / "out" / "SH030_v2_####.exr").string()));
    emit file->editingFinished();
    EXPECT_EQ(w.render_dir().toStdString(), QDir::toNativeSeparators(QString::fromStdString((root / "out").string())).toStdString());
    EXPECT_EQ(w.findChild<QLineEdit*>("renderName")->text(), "SH030_v2");
    // The type follows the extension: .dpx picks DPX (on the learned source), .mov a movie.
    w.findChild<QLineEdit*>("renderName")->setText("SH030_v3");
    EXPECT_TRUE(file->text().contains("SH030_v3_####.exr")) << file->text().toStdString();
    EXPECT_TRUE(w.findChild<QCheckBox*>("renderCreateDirs")->isChecked());
    QSettings().clear();
}

// The batch's AI fill (29 Oct 2026): after a shot's master, for EXR stills and sequences.
TEST(Batch, EndsWhenTheEngineDiesMidShot) {
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    // Review 28 Oct: the replies ran while the engine still read Ready, so the
    // batch sent its next job to the dead process and hung "running" for good.
    QSettings().clear();
    const auto root = aces_tmp("batch_dies");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    for (const char* f : {"A.1001.png", "A.1002.png", "clip.mov"}) write_text(root / "in" / f, "x");
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    QSettings().setValue("deliver/renderPadding", 5);
    QSettings().setValue("deliver/renderSeparator", "_");
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/usr/bin/env python3
import json, os, sys
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 1.0})
for line in sys.stdin:
    r = json.loads(line)
    if r.get("op") == "master":
        open(os.path.join(os.path.dirname(r["out"]), "req.json"), "w").write(line)
        sys.exit(3)   # dies mid-render
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    auto& q = w.batch_queue();
    app::DeliverChoice d;
    d.output = "sequence";
    std::filesystem::create_directories(root / "out");
    const auto ids = q.add(app::batch_shots_from({root / "in"}), d, QString::fromStdString((root / "out").string()), 1001);
    ASSERT_EQ(ids.size(), 2u);
    ASSERT_TRUE(w.batch_start());
    ASSERT_TRUE(wait_for([&] { return !w.batch_running(); }));
    EXPECT_EQ(q.find(ids[0])->status, "failed");
    EXPECT_EQ(q.find(ids[1])->status, "pending");   // not failed for an engine it never reached
    EXPECT_EQ(w.aces_engine()->state(), app::AcesEngine::State::Failed);
    // The batch numbers frames as the Deliver tab does.
    std::ifstream rf(root / "out" / "req.json");
    const auto req = json::parse(rf);
    EXPECT_EQ(req.value("padding", 0), 5);
    EXPECT_EQ(req.value("separator", std::string("?")), "_");
    QSettings().clear();
}

TEST(Batch, OneMasterAtATimeCancelByIdAndQuittingAsks) {
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    // Review 28 Oct: the shared engine runs one master at a time, is not reloaded
    // under one, cancels the one asked for, and quitting asks before stopping it.
    QSettings().clear();
    const auto root = aces_tmp("batch_one");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    for (const char* f : {"A.1001.png", "A.1002.png"}) write_text(root / "in" / f, "x");
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/usr/bin/env python3
import json, os, sys
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 1.0})
held = None
log = open(os.environ["RUDRA_TEST_LOG"], "a")
for line in sys.stdin:
    r = json.loads(line)
    log.write(line); log.flush()
    if r.get("op") == "quit": break
    if r.get("op") == "master":
        os.makedirs(r["out"], exist_ok=True)
        held = r["id"]   # holds it until cancelled
    if r.get("op") == "cancel" and r.get("target") == held:
        say({"id": held, "ok": True, "done": True, "cancelled": True, "frames": 0})
        held = None
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    const auto logf = root / "engine.log";
    qputenv("RUDRA_TEST_LOG", QByteArray::fromStdString(logf.string()));
    auto w = std::make_unique<app::MainWindow>(false);
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    auto* e = w->aces_engine();
    e->start(c);
    ASSERT_TRUE(wait_for([&] { return e->state() == app::AcesEngine::State::Ready; }));
    auto& q = w->batch_queue();
    app::DeliverChoice d;
    d.output = "sequence";
    const auto ids = q.add(app::batch_shots_from({root / "in"}), d, QString::fromStdString((root / "out").string()), 1001);
    ASSERT_EQ(ids.size(), 1u);
    ASSERT_TRUE(w->batch_start());
    ASSERT_TRUE(wait_for([&] { return e->busy(); }));
    // A second master is refused at once; the engine is not stopped or swapped under the render.
    QString err;
    e->request(QJsonObject{{"op", "master"}}, [&](const QJsonObject& o) { err = o.value("error").toString(); });
    EXPECT_EQ(err, app::AcesEngine::busy_text());
    EXPECT_FALSE(e->stop());
    app::AcesEngine::Config other = c;
    other.device = "cuda";
    EXPECT_FALSE(e->start(other));
    EXPECT_EQ(e->state(), app::AcesEngine::State::Ready);
    // Quitting asks; "Keep working" leaves it running.
    QString asked;
    w->quit_question = [&](const QString& t) { asked = t; return false; };
    EXPECT_FALSE(w->close());
    EXPECT_TRUE(asked.contains("the queue"));
    EXPECT_TRUE(w->batch_running());
    // "Stop and quit": the batch's own master is cancelled by its id.
    w->quit_question = [](const QString&) { return true; };
    EXPECT_TRUE(w->close());
    ASSERT_TRUE(wait_for([&] { return !w->batch_running(); }));
    EXPECT_FALSE(e->busy());
    std::ifstream lf(logf);
    std::string line, cancel;
    int master_id = -1;
    while (std::getline(lf, line)) {
        const auto j = json::parse(line);
        if (j.value("op", "") == "master") master_id = j.value("id", -1);
        if (j.value("op", "") == "cancel") cancel = line;
    }
    ASSERT_FALSE(cancel.empty());
    EXPECT_EQ(json::parse(cancel).value("target", -2), master_id);
    w.reset();
    qunsetenv("RUDRA_TEST_LOG");
    QSettings().clear();
}

TEST(Batch, RunsTheAiFillAfterAShotsMaster) {
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    QSettings().clear();
    const auto root = aces_tmp("batch_ai");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    for (const char* f : {"A.1001.png", "A.1002.png", "clip.mov"}) write_text(root / "in" / f, "x");
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/usr/bin/env python3
import json, os, sys
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 1.0})
for line in sys.stdin:
    r = json.loads(line)
    if r.get("op") == "quit": break
    if r.get("op") == "master":
        os.makedirs(r["out"], exist_ok=True)
        say({"id": r["id"], "ok": True, "done": True, "cancelled": False, "frames": 2})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    auto& q = w.batch_queue();
    app::DeliverChoice d;
    d.output = "sequence";
    const auto ids = q.add(app::batch_shots_from({root / "in"}), d, QString::fromStdString((root / "out").string()), 1001);
    ASSERT_EQ(ids.size(), 2u);   // the sequence and the movie
    q.set_ai_fill({}, true);       // every waiting shot
    EXPECT_TRUE(app::batch_effective(*q.find(ids[0])).ai_fill);
    EXPECT_TRUE(app::batch_output_text(*q.find(ids[0])).endsWith("+ AI fill"));
    q.set_ai_fill({ids[1]}, true);
    q.find(ids[1])->choice.output = "movie";
    EXPECT_FALSE(app::batch_effective(*q.find(ids[1])).ai_fill);   // a movie has none
    // The fill runs through the window's job; here a stand-in that finishes at once.
    std::vector<QString> filled;
    w.batch_runner().fill = [&](const app::BatchJob& j, QString*, std::function<void(bool, const QString&)> done) {
        filled.push_back(j.out);
        QTimer::singleShot(10, [done] { done(true, "AI fill: 2 frame(s)"); });
        return true;
    };
    ASSERT_TRUE(w.batch_start());
    ASSERT_TRUE(wait_for([&] { return !w.batch_running(); }));
    ASSERT_EQ(filled.size(), 1u);
    EXPECT_EQ(filled[0].toStdString(), (root / "out" / "A").string());
    EXPECT_EQ(q.find(ids[0])->status, "done");
    EXPECT_EQ(q.find(ids[0])->note, "AI fill done");
    EXPECT_EQ(q.find(ids[1])->status, "done");
    // Kept on disk with the job.
    app::BatchQueue again(root / "queue.json");
    EXPECT_TRUE(again.find(ids[0])->choice.ai_fill);
    QSettings().clear();
}

TEST(Deliver, Hdr10HevcAndProResXqAreTheLearnedEnginesAndSayP3) {
    // Review 28 Oct: HDR10 metadata in a learned PQ movie; XQ in the menu; P3 D65 limited said.
    app::DeliverChoice c;
    c.output = "movie";
    c.codec = "hevc10";
    c.encoding = "logc4";
    c.bits = 16;
    const auto fit = app::deliver_fit(c, true, true, false);
    EXPECT_EQ(fit.codec, "hevc10");
    EXPECT_EQ(fit.encoding, "pq");   // HEVC HDR10 is PQ, 10-bit
    EXPECT_EQ(fit.bits, 10);
    EXPECT_EQ(app::aces_deliver_fields(fit)["log_formats"].toString(), "hevc10");
    EXPECT_EQ(app::render_ext(fit), "mp4");
    EXPECT_EQ(app::deliver_signal(fit, true).container, QString::fromUtf8("MP4 — HEVC HDR10 (Main 10)"));
    EXPECT_EQ(app::deliver_signal(fit, true).primaries, "Rec.2020 container, P3 D65 limited");
    EXPECT_EQ(app::deliver_fit(c, false, true, false).codec, "prores422hq");   // the analytic route has no HEVC here
    c.codec = "prores4444xq";
    c.encoding = "pq";
    c.bits = 10;
    EXPECT_EQ(app::aces_deliver_fields(app::deliver_fit(c, true, true, false))["log_formats"].toString(), "prores4444xq");
    EXPECT_EQ(app::deliver_fit(c, false, true, false).codec, "prores4444");
}

TEST(GenFill, AFillIsReviewedBeforeItGoesOut) {
    // Review 28 Oct: A master / B fill / the invented pixels per frame, flicker flagged.
    QSettings().clear();
    const auto root = aces_tmp("fill_review");
    const auto dir = root / "SH010_aifill";
    std::filesystem::create_directories(dir / "review");
    QString why;
    EXPECT_FALSE(app::read_genfill_review(QString::fromStdString(dir.string()), &why));
    EXPECT_TRUE(why.contains("genfill.json"));
    write_text(dir / "genfill.json", R"({"model": "wan", "review": {"folder": "review", "exposure_stops": -3, "temporal_flag_stops": 0.25},
      "frames": [{"name": "SH010.1001.exr", "generated_fraction": 0.01, "temporal_excess_stops": null, "flagged": false},
                 {"name": "SH010.1002.exr", "generated_fraction": 0.02, "temporal_excess_stops": 0.6, "flagged": true}]})");
    for (const char* n : {"SH010.1001", "SH010.1002"})
        for (const char* s : {"a", "b", "mask"}) {
            QImage img(8, 4, QImage::Format_RGB888);
            img.fill(QColor(std::string(s) == "a" ? 10 : 200, 100, 50));
            ASSERT_TRUE(img.save(QString::fromStdString((dir / "review" / (std::string(n) + "." + s + ".png")).string())));
        }
    auto r = app::read_genfill_review(QString::fromStdString(dir.string()), &why);
    ASSERT_TRUE(r) << why.toStdString();
    ASSERT_EQ(r->frames.size(), 2u);
    EXPECT_FALSE(r->frames[0].temporal);
    EXPECT_EQ(r->flagged(), 1);
    EXPECT_FALSE(r->frames[1].mask.isEmpty());
    app::GenFillReviewDialog d(*r);
    EXPECT_EQ(d.current(), 1);   // the flagged frame first
    EXPECT_EQ(d.showing(), "b");
    QTest::keyClick(&d, Qt::Key_Space);
    EXPECT_EQ(d.showing(), "a");
    QTest::keyClick(&d, Qt::Key_M);
    EXPECT_EQ(d.showing(), "mask");
    QTest::keyClick(&d, Qt::Key_Left);
    EXPECT_EQ(d.current(), 0);
    EXPECT_TRUE(d.findChild<QLabel*>("fillReviewCaption")->text().contains("SH010.1001.exr"));
    EXPECT_FALSE(r->stopped);
    EXPECT_FALSE(d.findChild<QLabel*>("fillReviewSummary")->text().contains("Stopped"));
    // 1.5 row 60: a fill stopped part-way says so in the Review, with how far it got.
    {
        const auto sdir = root / "SH010_aifill_stopped";
        std::filesystem::create_directories(sdir / "review");
        write_text(sdir / "genfill.json", R"({"model": "wan", "review": {"folder": "review", "exposure_stops": -3, "temporal_flag_stops": 0.25},
          "stats": {"frames": 48, "cancelled": true, "frames_done": 1, "complete": false},
          "frames": [{"name": "SH010.1001.exr", "generated_fraction": 0.01, "temporal_excess_stops": null, "flagged": false}]})");
        auto rs = app::read_genfill_review(QString::fromStdString(sdir.string()), &why);
        ASSERT_TRUE(rs) << why.toStdString();
        EXPECT_TRUE(rs->stopped);
        EXPECT_EQ(rs->frames_total, 48);
        app::GenFillReviewDialog ds(*rs);
        EXPECT_TRUE(ds.findChild<QLabel*>("fillReviewSummary")->text().startsWith("Stopped part-way: 1 of 48 frames filled."))
            << ds.findChild<QLabel*>("fillReviewSummary")->text().toStdString();
        write_text(sdir / "genfill.json", R"({"model": "wan", "review": {"folder": "review"}, "stats": {"frames": 48, "cancelled": true}, "frames": []})");
        EXPECT_FALSE(app::read_genfill_review(QString::fromStdString(sdir.string()), &why));
        EXPECT_TRUE(why.contains("stopped before its first frame")) << why.toStdString();
    }
    // The window opens it from the Deliver tab (here without a window: read only).
    app::MainWindow w(false);
    EXPECT_TRUE(w.review_genfill(QString::fromStdString(dir.string())));
    // The model's parts are found under RUDRA_GENFILL_DIR, not a workstation's drive.
    write_text(root / "gf" / "Wan2.1-VACE-1.3B-diffusers" / "transformer" / "config.json", "{}");
    write_text(root / "gf" / "rudra_genfill_v5.safetensors", "x");   // 1.5 final: the region fill's LoRA (v3 retired)
    seed_as_v5(root / "gf" / "rudra_genfill_v5.safetensors");
    QSettings().remove("genfill/loraV5");   // found under RUDRA_GENFILL_DIR, not from a saved path
    qputenv("RUDRA_GENFILL_DIR", QByteArray::fromStdString((root / "gf").string()));
    QSettings().setValue("genfill/repo", QString::fromStdString(root.string()));
    write_text(root / "rudra" / "genfill" / "run.py", "");
    QSettings().setValue("genfill/python", "python3");
    auto s = app::genfill_setup(&why);
    EXPECT_TRUE(s) << why.toStdString();
    if (s) {
        // 4 Nov 2026: with nothing saved, a LoRA that verifies as v3 wins wherever it is (the
        // training workstation has one on G:); without one, the first that exists, here ours.
        EXPECT_TRUE(s->rerender);   // 1.5 final (7 Dec 2026): the region fill, v5 here
        EXPECT_TRUE(s->v5);   // ours, or a v5 this computer already has in its download folder
    }
    qunsetenv("RUDRA_GENFILL_DIR");
    QSettings().clear();
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(Deliver, ALearnedRenderIsNeverTheAnalyticLookInItsPlace) {
    // Review 28 Oct: the model chosen but failed or loading: the render is refused, not
    // silently swapped for the analytic reconstruction (a different look).
    QSettings().clear();
    const auto root = aces_tmp("no_fallback");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    std::filesystem::create_directories(root / "frames");
    for (const char* f : {"a.png", "b.png"}) {
        QImage img(4, 2, QImage::Format_RGB888);
        img.fill(QColor(250, 240, 230));
        ASSERT_TRUE(img.save(QString::fromStdString((root / "frames" / f).string())));
    }
    const auto cli = root / "rudra-native";
    write_text(cli, "#!/bin/sh\necho '{\"event\":\"error\",\"error\":\"no GPU\"}'\nexit 2\n");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    app::AcesEngine::Config c;
    c.cli = cli;
    c.package = root / "pkg";
    c.device = "cuda";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Failed; }));
    w.run("source-aces");   // 1.5.2: only an ACES source starts on the learned model
    w.open_source(QString::fromStdString((root / "frames").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.frame_count() == 2u; }));
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString((root / "out").string()));
    EXPECT_TRUE(w.deliver_learned_wanted());
    EXPECT_EQ(find<app::Seg>(w, "deliverSource")->on(), "aces");
    w.run("master");
    QCoreApplication::processEvents();
    EXPECT_FALSE(w.mastering());
    EXPECT_FALSE(w.aces_delivering());
    EXPECT_TRUE(w.findChild<QLabel*>("renderStatus")->text().startsWith("Not rendered")) << w.findChild<QLabel*>("renderStatus")->text().toStdString();
    EXPECT_FALSE(std::filesystem::exists(root / "out"));
    // Choosing Analytic is the colorist's call: then it renders the analytic master.
    w.set_deliver("source", "analytic");
    EXPECT_FALSE(w.deliver_learned_wanted());
    QSettings().clear();
}
#endif

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(Colorist, TrimsAreRememberedPerShotCopiedAndCarryExposureAndContrast) {
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    // Review 28 Oct: per-shot trims, copy / paste, and exposure and contrast trims reach the render.
    QSettings().clear();
    const auto root = aces_tmp("shot_trims");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    for (const char* shot : {"A", "B"}) {
        std::filesystem::create_directories(root / shot);
        for (const char* f : {"1.png", "2.png"}) {
            QImage img(4, 2, QImage::Format_RGB888);
            img.fill(QColor(250, 240, 230));
            ASSERT_TRUE(img.save(QString::fromStdString((root / shot / f).string())));
        }
    }
    const auto log = root / "requests.jsonl";
    const auto cli = root / "rudra-native";
    write_text(cli, std::string(R"(#!/usr/bin/env python3
import json, struct, sys
LOG = ")") + log.generic_string() + R"("
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 10.0})
for line in sys.stdin:
    r = json.loads(line)
    open(LOG, "a").write(line)
    if r.get("op") == "quit": break
    if r.get("op") == "preview":
        for k in ("model_out", "baseline_out"):
            if k in r: open(r[k], "wb").write(struct.pack("<24f", *([1.0] * 24)))
        if "codes_out" in r: open(r["codes_out"], "wb").write(struct.pack("<8f", *([0.5] * 8)))
        say({"id": r["id"], "ok": True, "width": 4, "height": 2, "bits": 8, "ms": 5.0, "reconstructed_fraction": 0.0,
             "peak": 1.0, "peak_plain": 1.0, "remaining_display_errors": 0, "new_negative_luminance": 0})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    auto last_preview = [&] {
        std::ifstream in(log);
        std::string line, last;
        while (std::getline(in, line))
            if (line.find("\"preview\"") != std::string::npos) last = line;
        return last.empty() ? json() : json::parse(last);
    };
    w.run("source-aces");   // 1.5.2: only an ACES source starts on the learned model
    w.open_source(QString::fromStdString((root / "A").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 0; }));
    aces_v2::AcesTrims a;
    a.exposure_ev = 0.5;
    a.contrast = 1.2;
    w.set_aces_trims(a);
    auto trim = [&](const char* k) {
        const json p = last_preview();
        return p.contains("trims") && p["trims"].is_object() ? p["trims"].value(k, 0.0) : 0.0;
    };
    ASSERT_TRUE(wait_for([&] { return trim("contrast") == 1.2; }));
    EXPECT_DOUBLE_EQ(trim("exposure_ev"), 0.5);
    EXPECT_EQ(w.findChild<QSlider*>("acesExposure")->value(), 5);
    w.copy_aces_trims();
    EXPECT_TRUE(w.findChild<QPushButton*>("acesTrimsPaste")->isEnabled());
    // Shot B: keeps the trims in hand until it gets its own.
    w.open_source(QString::fromStdString((root / "B").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 0 && w.frame_count() == 2u && w.shot_trim_key().endsWith("B"); }));
    aces_v2::AcesTrims b;
    b.strength = 0.5;
    w.set_aces_trims(b);
    // Back to A: its own trims return; then B's.
    w.open_source(QString::fromStdString((root / "A").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.shot_trim_key().endsWith("A"); }));
    EXPECT_EQ(w.aces_trims(), a);
    w.open_source(QString::fromStdString((root / "B").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.shot_trim_key().endsWith("B"); }));
    EXPECT_EQ(w.aces_trims(), b);
    w.paste_aces_trims();
    EXPECT_EQ(w.aces_trims(), a);
    EXPECT_EQ(*w.remembered_trims(w.shot_trim_key()), a);   // pasted onto B, and kept with it
    QSettings().clear();
}
#endif

TEST(Batch, AQueueFileThatCannotBeReadIsKeptAsideNotWrittenOver) {
    // Review 28 Oct: a corrupt queue was silently replaced by an empty one.
    const auto d = aces_tmp("batch_corrupt");
    const auto file = d / "queue.json";
    write_text(file, "{\"jobs\": [ {\"id\": \"x\", ");   // cut short
    app::BatchQueue q(file);
    EXPECT_TRUE(q.jobs().empty());
    EXPECT_TRUE(q.load_warning().contains("kept as")) << q.load_warning().toStdString();
    EXPECT_FALSE(std::filesystem::exists(file));
    int aside = 0;
    for (const auto& e : std::filesystem::directory_iterator(d))
        if (e.path().filename().string().rfind("queue.json.corrupt-", 0) == 0) {
            ++aside;
            std::ifstream in(e.path());
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            EXPECT_EQ(text, "{\"jobs\": [ {\"id\": \"x\", ");
        }
    EXPECT_EQ(aside, 1);
}

TEST(Deliver, LearnedTargetsReachTheEngineAndTheUiSetsThem) {
    // Review 28 Oct: PQ 2000 / 4000, HLG, the SDR pass; XQ and HEVC settable from the menu.
    app::DeliverChoice c;
    c.output = "movie";
    c.encoding = "pq";
    c.pq_peak = 4000;
    EXPECT_EQ(app::aces_deliver_fields(app::deliver_fit(c, true, true, false))["log"].toString(), "pq4000");
    EXPECT_EQ(app::deliver_signal(app::deliver_fit(c, true, true, false), true).transfer, QString::fromUtf8("PQ — ACES 2.0 HDR 4000 nits"));
    EXPECT_EQ(app::deliver_fit(c, false, true, false).pq_peak, 1000);   // the analytic PQ is graded on its tab
    c.encoding = "hlg";
    EXPECT_EQ(app::aces_deliver_fields(app::deliver_fit(c, true, true, false))["log"].toString(), "hlg1000");
    // 1.5 (3 Dec 2026): the analytic movie of a movie keeps HLG, the export queue's (HEVC 10-bit); a folder's is PQ
    const auto ahlg = app::deliver_fit(c, false, true, false);
    EXPECT_EQ(ahlg.encoding, "hlg");
    EXPECT_EQ(ahlg.codec, "hevc10");
    EXPECT_EQ(ahlg.bits, 10);
    EXPECT_EQ(app::deliver_fit(ahlg, false, true, false), ahlg);   // fitted once is fitted
    EXPECT_EQ(app::analytic_movie_format(ahlg), "hlg");
    EXPECT_EQ(app::deliver_signal(ahlg, false).container, QString::fromUtf8("MP4 — HEVC HLG (Main 10)"));
    EXPECT_EQ(app::deliver_fit(c, false, false, true).encoding, "pq");
    c.encoding = "sdr";
    EXPECT_EQ(app::aces_deliver_fields(app::deliver_fit(c, true, true, false))["log"].toString(), "sdr709");
    EXPECT_EQ(app::deliver_signal(app::deliver_fit(c, true, true, false), true).primaries, "Rec.709");
    c.codec = "hevc10";
    EXPECT_EQ(app::deliver_fit(c, true, true, false).encoding, "pq");   // HDR10 is PQ
    QSettings().clear();
    app::MainWindow w(false);
    w.set_deliver("codec", "prores4444xq");
    EXPECT_EQ(w.deliver_choice().codec, "prores4444xq");
    w.set_deliver("codec", "hevc10");
    EXPECT_EQ(w.deliver_choice().codec, "hevc10");
    auto* image = w.findChild<QComboBox*>("deliverImage");
    auto* codec = w.findChild<QComboBox*>("deliverCodec");
    ASSERT_TRUE(image && codec);
    for (const char* id : {"dpx12", "dpx16", "tiff16"}) {
        ASSERT_GE(image->findData(id), 0);
        w.set_deliver("image", id);
        EXPECT_EQ(w.deliver_choice().image, id);
    }
    for (const char* id : {"dnxhr_hqx", "dnxhr_444"}) {
        ASSERT_GE(codec->findData(id), 0);
        w.set_deliver("codec", id);
        EXPECT_EQ(w.deliver_choice().codec, id);
    }
    w.set_deliver("encoding", "hlg");
    EXPECT_EQ(w.deliver_choice().encoding, "hlg");
    w.set_deliver("pq_peak", "2000");
    EXPECT_EQ(w.deliver_choice().pq_peak, 2000);
    EXPECT_EQ(QSettings().value("deliver/pqPeak").toInt(), 2000);
    QSettings().clear();
}

TEST(Deliver, TwelveBitMoviesKeepDepthAndContainerThroughBatch) {
    app::DeliverChoice c;
    c.output = "movie";
    c.bits = 12;
    for (const char* id : {"prores4444xq", "dnxhr_hqx", "dnxhr_444"}) {
        c.codec = id;
        const auto restored = app::batch_choice_from(app::batch_choice_json(c));
        const auto fit = app::deliver_fit(restored, true, true, false);
        EXPECT_EQ(fit.bits, 12);
        EXPECT_EQ(app::render_ext(fit), c.dnx() ? "mxf" : "mov");
        EXPECT_EQ(app::aces_deliver_fields(fit)["log_formats"].toString(), c.codec + "_12");
        EXPECT_TRUE(app::deliver_pipe_label(fit, true).contains("12-bit"));
        EXPECT_NE(app::deliver_fit(restored, false, true, false).bits, 12);
    }
    c.codec = "prores422hq";
    EXPECT_EQ(app::deliver_fit(c, true, true, false).bits, 10);
    QSettings().clear();
    app::MainWindow w(false);
    w.set_deliver("codec", "prores422hq");
    w.set_deliver("bits", "12");
    EXPECT_EQ(w.deliver_choice().codec, "prores4444xq");
    w.set_deliver("codec", "dnxhr_hqx");
    EXPECT_EQ(w.deliver_choice().bits, 12);
    w.set_deliver("codec", "hevc10");
    EXPECT_EQ(w.deliver_choice().bits, 10);
    QSettings().clear();
}

TEST(Scopes, TheParadeIsOnThePqScaleAndCountsWhatIsOutOfGamut) {
    // Review 28 Oct: RGB parade, PQ code scale, out-of-P3 / out-of-Rec.2020 share.
    PlanarBuffer img(3, 10, 10, 0.0203f / 1.0f);   // diffuse white grey: 203 nits
    // One pixel far outside P3 (a Rec.709 value with a negative blue).
    img.plane(0)[0] = 0.05f;
    img.plane(1)[0] = 0.0f;
    img.plane(2)[0] = -0.01f;
    const auto q = app::qc_scope(img, 300, 120);
    ASSERT_FALSE(q.empty());
    EXPECT_EQ(q.parade.width(), 300);
    EXPECT_NEAR(q.out_p3, 0.01, 1e-9);
    EXPECT_GT(q.out_2020, 0.0);
    EXPECT_GT(q.peak_nits, 203.0);
    // The 203-nit trace sits at PQ(203) in every panel.
    const int row = int(std::lround((1.0 - rudra::pq_oetf(203.0f)) * 119));
    EXPECT_GT(q.parade.pixelColor(199, row).alpha(), 0);   // the G panel, the last column
    app::ParadeView v;
    v.set_scope(q);
    EXPECT_FALSE(v.scope().empty());
    EXPECT_TRUE(app::qc_scope(PlanarBuffer{}, 300, 120).empty());
}

TEST(Batch, TheListUpdatesInPlaceSoAnEditSurvivesARun) {
    // Review 28 Oct: the list was rebuilt on every progress frame, closing any inline editor.
    QSettings().clear();
    const auto root = aces_tmp("batch_inplace");
    QSettings().setValue("batch/file", QString::fromStdString((root / "queue.json").string()));
    for (const char* f : {"A.1001.png", "A.1002.png", "clip.mov"}) write_text(root / "in" / f, "x");
    app::MainWindow w(false);
    auto& q = w.batch_queue();
    const auto ids = q.add(app::batch_shots_from({root / "in"}), w.deliver_choice(), QString::fromStdString(root.string()), 1001);
    ASSERT_EQ(ids.size(), 2u);
    w.open_batch();
    auto* list = w.findChild<QTreeWidget*>("batchList");
    ASSERT_NE(list, nullptr);
    QTreeWidgetItem* first = list->topLevelItem(0);
    q.find(ids[0])->done = 5;   // progress: the same shots
    q.touch();
    EXPECT_EQ(list->topLevelItem(0), first);   // the same row, updated
    q.remove({ids[1]});                       // the shots changed: rebuilt
    EXPECT_EQ(list->topLevelItemCount(), 1);
    QSettings().clear();
}

TEST(JsonLines, WholeLinesInAnyPiecesAndNothingElse) {
    app::JsonLines j;
    std::vector<QJsonObject> got;
    auto take = [&](const QJsonObject& o) { got.push_back(o); };
    j.feed("{\"a\":1}\r\n{\"b\"", take);
    EXPECT_EQ(got.size(), 1u);
    j.feed(":2}\nWarning: not json\n[1,2]\n", take);
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[1].value("b").toInt(), 2);
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(Deliver, ATypedTimecodeIsCheckedAtTheMoviesOwnRate) {
    // Review 28 Oct: a 29.97 movie's ;29 frames were refused (checked at 24); frames send their rate.
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    if (QStandardPaths::findExecutable("ffmpeg").isEmpty()) GTEST_SKIP() << "ffmpeg is not on the PATH";
    QSettings().clear();
    const auto root = aces_tmp("tc2997");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    const auto movie = root / "clip.mov";
    const std::string cmd = "ffmpeg -v error -y -f lavfi -i testsrc2=s=64x36:r=30000/1001:d=1 -pix_fmt yuv420p -c:v libx264 \"" +
                            movie.string() + "\"";
    ASSERT_EQ(std::system(cmd.c_str()), 0);
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/usr/bin/env python3
import json, sys
print(json.dumps({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 1.0}), flush=True)
for line in sys.stdin:
    if json.loads(line).get("op") == "quit": break
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::MainWindow w(false);
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    w.run("source-aces");   // 1.5.2: only an ACES source starts on the learned model
    w.open_source(QString::fromStdString(movie.string()), true);
    ASSERT_TRUE(wait_for([&] { return w.frame_count() > 0u; }));
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString((root / "out").string()));
    w.findChild<QLineEdit*>("renderName")->setText("SH010");
    w.findChild<QLineEdit*>("renderTimecode")->setText("01:00:00;29");
    w.set_deliver("output", "movie");
    QString why;
    const QJsonObject req = w.aces_deliver_request(&why);
    EXPECT_FALSE(req.isEmpty()) << why.toStdString();
    EXPECT_EQ(req.value("timecode").toString(), "01:00:00;29");
    QSettings().clear();
}
#endif

TEST(AppLayout, TheScopesSitBesideTheViewerAndTheirButtonHidesThem) {
    // 29 Oct 2026: the scopes in their own column beside the viewer, a Scopes button on the viewer bar.
    QSettings().clear();
    app::MainWindow w(false);
    w.resize(1800, 1000);
    w.show();
    auto* dock = w.findChild<QWidget*>("scopesDock");
    auto* btn = w.findChild<QPushButton*>("scopesBtn");
    ASSERT_NE(dock, nullptr);
    ASSERT_NE(btn, nullptr);
    EXPECT_TRUE(dock->isAncestorOf(w.findChild<QWidget*>("scopes")));            // not in the right panel any more
    EXPECT_FALSE(w.findChild<QWidget*>("railRight")->isAncestorOf(w.findChild<QWidget*>("scopes")));
    const bool on = dock->isVisible();
    EXPECT_EQ(btn->isChecked(), on);
    btn->click();
    EXPECT_EQ(dock->isVisible(), !on);
    EXPECT_EQ(btn->isChecked(), !on);
    w.run("scopes");   // the toolbar icon and the menu do the same
    EXPECT_EQ(dock->isVisible(), on);
    EXPECT_EQ(btn->isChecked(), on);
    // Simple: the scopes show on Check only, and the button still shows or hides them.
    w.set_workspace("simple");
    EXPECT_FALSE(dock->isVisible());
    EXPECT_FALSE(btn->isHidden());
    // 1.5 final (approved mockup p18): on Look the scopes float over the picture as one nits waveform.
    auto* floating = w.findChild<QWidget*>("scopeFloat");
    ASSERT_NE(floating, nullptr);
    btn->click();
    EXPECT_FALSE(dock->isVisible());
    EXPECT_TRUE(floating->isVisible());
    EXPECT_TRUE(btn->isChecked());
    w.show_tab("check");
    EXPECT_TRUE(dock->isVisible());
    EXPECT_FALSE(floating->isVisible());
    btn->click();
    EXPECT_FALSE(dock->isVisible());
    QSettings().clear();
}

TEST(AppLayout, PictureOnlyOpensThePanelsAsFloatingWidgets) {
    // 1.5 final (6 Dec 2026, approved canvas): Picture only's rail of icons opens the panels as floating widgets that
    // hold the panels' own cards; leaving Picture only puts the cards back.
    QSettings().clear();
    app::MainWindow w(false);
    w.resize(1440, 900);
    w.show();
    (void)QTest::qWaitForWindowExposed(&w);
    auto* rail = w.findChild<QWidget*>("widgetRail");
    auto* look = w.findChild<QWidget*>("float_look");
    auto* card = w.findChild<QWidget*>("recReconCard");
    ASSERT_NE(rail, nullptr);
    ASSERT_NE(look, nullptr);
    ASSERT_NE(card, nullptr);
    QWidget* home = card->parentWidget();
    EXPECT_FALSE(rail->isVisible());
    w.set_picture_only(true);
    QApplication::processEvents();
    EXPECT_TRUE(rail->isVisible());
    EXPECT_TRUE(look->isVisible());                     // Look and the prompt start open
    EXPECT_TRUE(look->isAncestorOf(card));              // the panel's own card, not a copy
    EXPECT_TRUE(w.findChild<QWidget*>("float_ai")->isVisible());
    EXPECT_FALSE(w.findChild<QWidget*>("float_health")->isVisible());
    w.findChild<QPushButton*>("rail_health")->click();
    EXPECT_TRUE(w.findChild<QWidget*>("float_health")->isVisible());
    EXPECT_TRUE(w.findChild<QWidget*>("float_health")->isAncestorOf(w.findChild<QWidget*>("recHealthCard")));
    EXPECT_TRUE(w.findChild<QPushButton*>("rail_health")->isChecked());
    w.findChild<QAction*>("act:widget-highlights")->trigger();   // Ctrl+3
    EXPECT_TRUE(w.picture_widget_open("highlights"));
    // Esc closes the widgets; the rail stays
    QTest::keyClick(&w, Qt::Key_Escape);
    EXPECT_FALSE(look->isVisible());
    EXPECT_FALSE(w.picture_widget_open("health"));
    EXPECT_TRUE(rail->isVisible());
    // the rail's last icon: the panels back, the cards home
    w.findChild<QPushButton*>("rail_panels")->click();
    EXPECT_FALSE(w.picture_only());
    EXPECT_FALSE(rail->isVisible());
    EXPECT_EQ(card->parentWidget(), home);
    EXPECT_TRUE(w.findChild<QWidget*>("railRight")->isAncestorOf(card));
    QSettings().clear();
}

TEST(AppLayout, PictureOnlyHidesThePanelsAndTabTogglesIt) {
    // 1.5 final (6 Dec 2026, approved mockup p18): Panels | Picture only on the toolbar; Tab toggles it.
    QSettings().clear();
    app::MainWindow w(false);
    w.resize(1440, 900);
    w.show();
    auto* left = w.findChild<QWidget*>("railLeft");
    auto* right = w.findChild<QWidget*>("railRight");
    auto* pic = w.findChild<QPushButton*>("pictureOnlyBtn");
    auto* panels = w.findChild<QPushButton*>("panelsBtn");
    ASSERT_NE(pic, nullptr);
    ASSERT_NE(panels, nullptr);
    const bool l = left->isVisible(), r = right->isVisible();
    EXPECT_TRUE(panels->isChecked());
    pic->click();
    EXPECT_TRUE(w.picture_only());
    EXPECT_FALSE(left->isVisible());
    EXPECT_FALSE(right->isVisible());
    EXPECT_TRUE(pic->isChecked());
    // the scopes float while the panels are away
    w.run("scopes");
    EXPECT_FALSE(w.findChild<QWidget*>("scopesDock")->isVisible());
    w.run("scopes");
    panels->click();
    EXPECT_FALSE(w.picture_only());
    EXPECT_EQ(left->isVisible(), l);
    EXPECT_EQ(right->isVisible(), r);
    // Tab, from the window
    w.findChild<QAction*>("act:picture-only")->trigger();
    EXPECT_TRUE(w.picture_only());
    w.findChild<QAction*>("act:picture-only")->trigger();
    EXPECT_FALSE(w.picture_only());
    // the strip's key hints, on Simple
    w.set_workspace("simple");
    auto* hints = w.findChild<QLabel*>("timelineHints");
    ASSERT_NE(hints, nullptr);
    EXPECT_TRUE(hints->isVisible());
    EXPECT_EQ(hints->text(), QStringLiteral("Space play \u00b7 Tab full screen \u00b7 S scopes \u00b7 \u2190 \u2192 a frame"));
    QSettings().clear();
}

// ---------------------------------------------------------------------------
// The start screen (29 Oct 2026, splash.hpp).
// ---------------------------------------------------------------------------
#include "splash.hpp"

TEST(Splash, PaintsTheMarkTheWordAndTheProgress) {
    app::Splash s;
    EXPECT_EQ(s.size(), QSize(app::Splash::kWidth, app::Splash::kHeight));
    s.set_status("Loading the model");
    s.set_progress(1.7);                       // clamped
    EXPECT_EQ(s.status(), "Loading the model");
    EXPECT_DOUBLE_EQ(s.progress(), 1.0);
    s.settle();
    QImage img(s.size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    s.render(&img);
    // The Pro ground (#1c1c1c), the accent dot of the lockup, the lit mark at 40 %
    // height, and the 2 px rule filled with the accent (here: full).
    EXPECT_EQ(img.pixelColor(5, 5), QColor(0x1c, 0x1c, 0x1c));
    EXPECT_EQ(img.pixelColor(28, 30), QColor(0x0a, 0x84, 0xff));
    int lit = 0;
    const int cy = int(app::Splash::kHeight * 0.40);
    for (int y = cy - 30; y < cy + 30; ++y)
        for (int x = app::Splash::kWidth / 2 - 4; x <= app::Splash::kWidth / 2 + 4; ++x)
            if (img.pixelColor(x, y).lightness() > 160) ++lit;
    EXPECT_GT(lit, 10);
    const QColor rule = img.pixelColor(app::Splash::kWidth / 2 - 90, cy + 150);
    EXPECT_GT(rule.blue(), 200);
    EXPECT_LT(rule.red(), 60);
}

TEST(Splash, FinishFadesOutOnceTheWindowIsUp) {
    app::Splash s;
    s.show();
    QWidget w;
    w.show();
    s.finish(&w, 50);
    ASSERT_TRUE(wait_for([&] { return !s.isVisible(); }, 3000));
    EXPECT_DOUBLE_EQ(s.progress(), 1.0);
}

// ---------------------------------------------------------------------------
// Simple (29 Oct 2026): Look, Check, Deliver, and the first-run tips.
// ---------------------------------------------------------------------------
#include "coach_marks.hpp"

TEST(AppSimple, LookCheckDeliverAndAdvancedGoesToFull) {
    QSettings().clear();
    Window win("simple");
    auto& w = win.w;
    // Three numbered tabs; Grade is Full's.
    EXPECT_EQ(w.findChild<QPushButton*>("tabRec")->text(), "1  Look");
    EXPECT_EQ(w.findChild<QPushButton*>("tabCheck")->text(), "2  Check");
    EXPECT_EQ(w.findChild<QPushButton*>("tabDeliver")->text(), "3  Deliver");
    EXPECT_TRUE(win.shown(win.get("tabCheck")));
    EXPECT_FALSE(win.shown(win.get("tabGrade")));
    // The screen keeps to the picture: no compare line, pipeline, probe, collections or model card.
    for (const char* id : {"compareBar", "pipe", "probeBtn", "probePanelWrap", "collections", "modelCard", "viewMode",
                           "viewLayer", "changesBtn", "inventedBtn", "guideBtn", "frameStats", "recSourceCard",
                           "mode", "preserve", "scopesDock"})
        EXPECT_FALSE(win.shown(win.get(id))) << id;
    for (const char* id : {"holdHint", "viewMenuBtn", "zoomSeg", "scopesBtn", "emptySimple", "lookAdvanced", "lookWaiting"})
        EXPECT_TRUE(win.shown(win.get(id))) << id;
    // No learned model: the analytic look (1.0's guaranteed path) with Exposure, Strength and Peak.
    EXPECT_TRUE(win.shown(win.get("recAnalytic")));
    EXPECT_TRUE(win.shown(win.get("recReconCard")));
    EXPECT_EQ(w.findChild<QLabel*>("recReconTitle")->text(), "Look");
    EXPECT_FALSE(win.shown(win.get("emptyFull")));
    EXPECT_EQ(w.findChild<QLabel*>("holdHint")->text(), "Hold B for the original SDR");
    // While the wipe is up the hint says which side is which (31 Oct 2026).
    w.action("wipe")->trigger();
    EXPECT_EQ(w.findChild<QLabel*>("holdHint")->text(), "Wipe: SDR left | RUDRA right");
    w.action("wipe")->trigger();
    EXPECT_EQ(w.findChild<QLabel*>("holdHint")->text(), "Hold B for the original SDR");
    // The viewer fills what the compare line and the pipeline left.
    const auto tools = win.box(win.get("viewerTools")), viewer = win.box(win.get("viewer")), time = win.box(win.get("transport"));
    EXPECT_EQ(viewer[1], tools[1] + tools[3]);
    EXPECT_EQ(time[1], viewer[1] + viewer[3]);
    // Check: the summary, the stills, the scopes beside the picture.
    w.findChild<QPushButton*>("tabCheck")->click();
    EXPECT_EQ(w.shown_tab(), "check");
    EXPECT_TRUE(win.shown(win.get("checkSummary")));
    EXPECT_TRUE(win.shown(win.get("scopesDock")));
    EXPECT_EQ(w.findChild<QLabel*>("checkPeak")->text(), "—");
    // Deliver: four choices; Custom… opens the full card.
    w.findChild<QPushButton*>("tabDeliver")->click();
    EXPECT_FALSE(win.shown(win.get("scopesDock")));
    EXPECT_TRUE(win.shown(win.get("deliverPresets")));
    EXPECT_EQ(w.deliver_preset(), "master");
    EXPECT_FALSE(win.shown(win.get("deliverFullCards")));
    for (const char* id : {"renderTimecode", "renderReel", "renderStart", "btnReprocess"}) EXPECT_FALSE(win.shown(win.get(id))) << id;
    EXPECT_TRUE(win.shown(win.get("renderFile")));
    EXPECT_TRUE(win.shown(win.get("btnMaster")));
    auto* presets = dynamic_cast<app::Seg*>(win.get("deliverPreset"));
    ASSERT_NE(presets, nullptr);
    EXPECT_FALSE(presets->button("hdr10")->isEnabled());   // no shot: no movie
    presets->button("custom")->click();
    EXPECT_EQ(w.deliver_preset(), "custom");
    EXPECT_TRUE(win.shown(win.get("deliverFullCards")));
    presets->button("master")->click();
    EXPECT_EQ(w.deliver_preset(), "master");
    EXPECT_FALSE(win.shown(win.get("deliverFullCards")));
    // Grade asked for in Simple shows Look; Check asked for in Full shows Reconstruct.
    w.show_tab("grade");
    EXPECT_EQ(w.shown_tab(), "rec");
    // Advanced: Full, as it was.
    w.findChild<QPushButton*>("lookAdvanced")->click();
    EXPECT_EQ(w.workspace(), "full");
    w.show_tab("check");
    EXPECT_EQ(w.shown_tab(), "rec");
    EXPECT_EQ(w.findChild<QPushButton*>("tabRec")->text(), "Reconstruct");
    for (const char* id : {"pipe", "recAnalytic", "frameStats", "mediaPanel", "emptyFull"})   // 1.2.6: Media
        EXPECT_TRUE(win.shown(win.get(id))) << id;
    for (const char* id : {"holdHint", "viewMenuBtn", "tabCheck", "deliverPresets", "emptySimple", "compareBar"})   // no shot: nothing to compare
        EXPECT_FALSE(win.shown(win.get(id))) << id;
    QSettings().clear();
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(AppSimple, PresetsSetTheDeliverChoice) {
#ifdef _WIN32
    if (!qEnvironmentVariableIsSet("RUDRA_TEST_PYTHON")) GTEST_SKIP() << "set RUDRA_TEST_PYTHON for the Windows test engine";
#endif
    QSettings().clear();
    app::MainWindow w(false);
    w.set_workspace("simple");
    w.add_files({decode_dir() / "png8_rgb.png", decode_dir() / "png8_rgb.png"});   // a folder's worth: movies allowed
    // No learned model: the grading master is the analytic EXR; the movies need the model.
    w.apply_deliver_preset("master");
    EXPECT_EQ(w.deliver_preset(), "master");
    EXPECT_EQ(w.deliver_choice().source, "analytic");
    EXPECT_EQ(w.deliver_choice().output, "sequence");
    EXPECT_EQ(w.deliver_choice().gamut, "ap0");
    w.apply_deliver_preset("hdr10");
    EXPECT_EQ(w.deliver_preset(), "master");   // refused, nothing changed
    auto* presets = dynamic_cast<app::Seg*>(w.findChild<QWidget*>("deliverPreset"));
    ASSERT_NE(presets, nullptr);
    EXPECT_FALSE(presets->button("hdr10")->isEnabled());
    EXPECT_TRUE(presets->button("hdr10")->toolTip().contains("learned ACES 2.0 model"));
#ifdef RUDRA_HAVE_STILL_DECODE
    // The learned model running (a stand-in engine): the movies, through it.
    const auto root = aces_tmp("simple-presets");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    const auto cli = root / "rudra-native";
    write_text(cli, R"(#!/usr/bin/env python3
import json, sys
def say(o): sys.stdout.write(json.dumps(o) + "\n"); sys.stdout.flush()
if sys.argv[1:2] != ["aces-v2-serve"]: sys.exit(64)
say({"event": "ready", "device": "cpu", "runtime": "libtorch", "load_ms": 1.0})
for line in sys.stdin:
    r = json.loads(line)
    if r.get("op") == "quit": break
    say({"id": r.get("id"), "ok": False, "error": "not in this test"})
)");
    std::filesystem::permissions(cli, std::filesystem::perms::owner_all);
    app::AcesEngine::Config c;
    c.cli = stand_in_program(cli);
    c.package = root / "pkg";
    c.device = "cpu";
    w.aces_engine()->start(c);
    ASSERT_TRUE(wait_for([&] { return w.aces_engine()->state() == app::AcesEngine::State::Ready; }));
    w.apply_deliver_preset("hdr10");
    EXPECT_EQ(w.deliver_preset(), "hdr10");
    EXPECT_EQ(w.deliver_choice().source, "aces");
    EXPECT_EQ(w.deliver_choice().output, "movie");
    EXPECT_EQ(w.deliver_choice().codec, "hevc10");
    EXPECT_EQ(w.deliver_choice().encoding, "pq");
    EXPECT_EQ(w.deliver_choice().pq_peak, 1000);
    w.apply_deliver_preset("hlg");
    EXPECT_EQ(w.deliver_preset(), "hlg");
    EXPECT_EQ(w.deliver_choice().codec, "prores422hq");
    EXPECT_EQ(w.deliver_choice().encoding, "hlg");
    w.apply_deliver_preset("master");
    EXPECT_EQ(w.deliver_preset(), "master");
    EXPECT_EQ(w.deliver_choice().source, "aces");
#endif
    QSettings().clear();
}
#endif  // RUDRA_HAVE_STILL_DECODE

TEST(AppSimple, TheViewMenuDoesWhatTheCompareControlsDid) {
    QSettings().clear();
    app::MainWindow w(false);
    w.set_workspace("simple");
    auto* menu = w.findChild<QMenu*>("viewMenu");
    ASSERT_NE(menu, nullptr);
    auto act = [&](const char* id) {
        auto* a = menu->findChild<QAction*>(id);
        EXPECT_NE(a, nullptr) << id;
        if (a) a->trigger();
    };
    act("viewSdr");
    EXPECT_EQ(w.session().show, "sdr_203");   // the SDR as opened, not the baseline (10 Dec 2026)
    EXPECT_TRUE(w.findChild<QPushButton*>("viewMenuBtn")->text().contains("Original SDR"));
    w.session().set_wipe_sources("model", "sdr");   // sides left flipped by an earlier A | B
    w.session().toggle_wipe();
    act("viewWipe");
    EXPECT_TRUE(w.session().wipe.has_value());
    EXPECT_EQ(w.session().wipe_left, "sdr_203");   // what the item says: SDR left, HDR right
    EXPECT_EQ(w.session().wipe_right, "model");
    act("viewFalseColour");
    EXPECT_EQ(w.session().view_layer, 1);
    act("viewChanged");
    EXPECT_TRUE(w.session().show_changes);
    act("viewHdr");
    EXPECT_EQ(w.session().show, "model");
    EXPECT_FALSE(w.session().wipe.has_value());
    EXPECT_EQ(w.session().view_layer, 0);
    EXPECT_FALSE(w.session().show_changes);
    EXPECT_TRUE(w.findChild<QPushButton*>("viewMenuBtn")->text().contains("HDR"));
    QSettings().clear();
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(AppSimple, TheWelcomeThenFourTipsOnceAndHelpBringsThemBack) {
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    auto* coach = w.coach_marks();
    ASSERT_NE(coach, nullptr);
    // A new user: the welcome card (show_getting_started_once, after the first-run check).
    w.show_getting_started_once();
    EXPECT_EQ(QSettings().value("help/gettingStarted").toInt(), 2);
    EXPECT_EQ(w.sheet(), nullptr);   // not the five pages any more
    QTest::qWait(700);
    ASSERT_TRUE(coach->isVisible());
    EXPECT_TRUE(coach->welcoming());
    EXPECT_EQ(w.findChild<QPushButton*>("coachSkip")->text(), "I know RUDRA — no tips");
    w.findChild<QPushButton*>("coachNext")->click();   // Got it
    EXPECT_FALSE(coach->isVisible());
    EXPECT_EQ(w.workspace(), "simple");
    EXPECT_TRUE(w.tips_pending());   // the tips wait for a shot
    // A shot opens: the four tips.
    w.add_files({decode_dir() / "png8_rgb.png"});
    QTest::qWait(1100);
    ASSERT_TRUE(coach->isVisible());
    EXPECT_FALSE(coach->welcoming());
    EXPECT_EQ(coach->count(), 4);
    EXPECT_EQ(coach->step(), 0);
    EXPECT_FALSE(coach->hole().isEmpty());   // the viewer, lit
    EXPECT_EQ(w.findChild<QLabel*>("coachCount")->text(), "Tip 1 of 4");
    EXPECT_EQ(w.findChild<QLabel*>("coachTitle")->text(), "This is your HDR");
    // The viewer has no room beside it: the card sits over its lower part, inside the window.
    EXPECT_TRUE(coach->rect().contains(QRect(coach->card()->pos(), coach->card()->size())));
    w.findChild<QPushButton*>("coachNext")->click();
    EXPECT_EQ(w.findChild<QLabel*>("coachTitle")->text(), "Shape it");
    // The trims: the card beside them, not over them.
    EXPECT_FALSE(QRect(coach->card()->pos(), coach->card()->size()).intersects(coach->hole()));
    w.findChild<QPushButton*>("coachNext")->click();
    EXPECT_EQ(w.shown_tab(), "check");           // each tip brings its tab forward
    EXPECT_TRUE(win.shown(win.get("scopesDock")));
    EXPECT_FALSE(coach->hole().isEmpty());
    w.findChild<QPushButton*>("coachNext")->click();
    EXPECT_EQ(w.shown_tab(), "deliver");
    EXPECT_EQ(w.findChild<QPushButton*>("coachNext")->text(), "Done");
    EXPECT_FALSE(coach->hole().isEmpty());
    w.findChild<QPushButton*>("coachNext")->click();
    EXPECT_FALSE(coach->isVisible());
    EXPECT_EQ(w.shown_tab(), "rec");
    EXPECT_TRUE(QSettings().value("help/tipsDone").toBool());
    // Once: not again.
    w.show_tips_once();
    QTest::qWait(700);
    EXPECT_FALSE(coach->isVisible());
    // Help > Show tips: again, from Full too; Esc skips.
    w.set_workspace("full");
    QAction* tips = w.findChild<QAction*>("showTips");
    ASSERT_NE(tips, nullptr);
    tips->trigger();
    EXPECT_TRUE(coach->isVisible());
    EXPECT_EQ(w.workspace(), "simple");
    QTest::keyClick(coach, Qt::Key_Escape);
    EXPECT_FALSE(coach->isVisible());
    QSettings().clear();
}

TEST(AppSimple, NoTipsMeansNone) {
    QSettings().clear();
    app::MainWindow w(false);
    w.show();
    (void)QTest::qWaitForWindowExposed(&w);
    w.show_welcome_tips();
    ASSERT_TRUE(w.coach_marks()->isVisible());
    w.findChild<QPushButton*>("coachSkip")->click();   // I know RUDRA
    EXPECT_FALSE(w.coach_marks()->isVisible());
    EXPECT_TRUE(QSettings().value("help/tipsDone").toBool());
    EXPECT_FALSE(w.tips_pending());
    w.add_files({decode_dir() / "png8_rgb.png"});
    QTest::qWait(1100);
    EXPECT_FALSE(w.coach_marks()->isVisible());
    QSettings().clear();
}
#endif  // RUDRA_HAVE_STILL_DECODE

// ---------------------------------------------------------------------------
// Model downloads and About (29 Oct 2026).
// ---------------------------------------------------------------------------
#include <QCryptographicHash>
#include <QProgressBar>
#include <QTemporaryDir>
#include "model_dialogs.hpp"
#include "model_downloads.hpp"

namespace {

QString sha256_of(const QByteArray& b) { return QString::fromLatin1(QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex()); }

// A served model: two files under `src`, an index naming them by file:// URL.
QByteArray served_index(const QString& src, const QByteArray& a, const QByteArray& b, const QString& sha_b = {}) {
    QDir().mkpath(src);
    for (const auto& [n, data] : std::vector<std::pair<QString, QByteArray>>{{"manifest.json", a}, {"weights.bin", b}}) {
        QFile f(src + "/" + n);
        f.open(QIODevice::WriteOnly);
        f.write(data);
    }
    QJsonArray files;
    files.append(QJsonObject{{"path", "manifest.json"}, {"url", QUrl::fromLocalFile(src + "/manifest.json").toString()},
                             {"size", a.size()}, {"sha256", sha256_of(a)}});
    files.append(QJsonObject{{"path", "sub/weights.bin"}, {"url", QUrl::fromLocalFile(src + "/weights.bin").toString()},
                             {"size", b.size()}, {"sha256", sha_b.isEmpty() ? sha256_of(b) : sha_b}});
    QJsonArray models;
    models.append(QJsonObject{{"id", "demo"}, {"title", "Demo model"}, {"version", "1.0"}, {"channel", "preview"},
                              {"kind", "package"}, {"summary", "a test"}, {"licence", "Apache-2.0"},
                              {"folder", "demo_pkg"}, {"files", files}});
    return QJsonDocument(QJsonObject{{"version", 1}, {"models", models}}).toJson();
}

}  // namespace

// 16 Nov 2026 (1.2.5): Check this computer offers what is missing, ticks the learned model, installs the
// ticked ones and says so; the toolbar's Check and Help open it.
TEST(AppCheck, TheWindowOffersWhatIsMissingAndInstallsTheTickedOnes) {
    QSettings().clear();
    QTemporaryDir tmp;
    QSettings().setValue("models/indexUrl", QUrl::fromLocalFile(tmp.path() + "/none.json").toString());
    app::MainWindow w(false);
    w.set_model_roots({std::filesystem::path(tmp.path().toStdString()) / "roots"});
    auto* md = w.model_downloads();
    md->set_root(tmp.path() + "/models");
    auto models = *app::parse_model_index(served_index(tmp.path() + "/src", "{}", QByteArray(100000, 'w')));
    models[0].kind = "aces_v2";   // the learned model: recommended, ticked
    models[0].channel = "release";
    md->set_models(models);
    ASSERT_NE(find<app::IconButton>(w, "iCheck"), nullptr);
    EXPECT_EQ(w.action("system-check")->text(), "Check this computer…");
    w.run("system-check");
    auto* d = find<app::SystemCheckDialog>(w, "systemCheck");
    ASSERT_NE(d, nullptr);
    EXPECT_TRUE(d->isVisible());
    app::MachineFacts f;
    f.windows = true;
    f.os = "Windows 11";
    f.windows_build = 26100;
    f.cpu_arch = "x86_64";
    f.gpus = std::vector<app::GpuFact>{{"NVIDIA GeForce RTX 4080 Laptop GPU", 11.7}};
    f.ram_gb = 32;
    f.free_gb = 120;
    d->set_facts(f);
    auto* tick = d->findChild<QCheckBox*>("checkTick_demo");
    ASSERT_NE(tick, nullptr);
    EXPECT_TRUE(tick->isChecked());
    EXPECT_EQ(d->findChild<QLabel*>("checkState_demo")->text(), "Not installed");
    EXPECT_TRUE(d->findChild<QLabel*>("checkSummary")->text().contains("Install selected"));
    // 12 GB: AI fill's setup is not offered, and says why.
    auto* setup = d->findChild<QPushButton*>("checkAifillSetup");
    ASSERT_NE(setup, nullptr);
    EXPECT_FALSE(setup->isEnabled());
    if (auto* t = d->findChild<QCheckBox*>("checkTick_aifillSetup")) {   // 1.3.2: nor in Install selected
        EXPECT_FALSE(t->isEnabled());
        EXPECT_FALSE(t->isChecked());
    }
    EXPECT_EQ(d->findChild<QPushButton*>("checkInstall")->text(), "Install selected (1)");
    d->install_selected();
    ASSERT_TRUE(wait_for([&] { return md->state("demo") == app::InstallState::Installed && md->active().isEmpty(); }));
    QApplication::processEvents();
    EXPECT_EQ(d->findChild<QLabel*>("checkState_demo")->text(), "Installed and checked");
    EXPECT_TRUE(d->findChild<QLabel*>("checkProgressText")->text().contains("Demo model: installed and checked"));
    EXPECT_TRUE(d->report().contains("Demo model 1.0: installed"));
    EXPECT_TRUE(d->report().contains("[Warning] AI fill (optional)"));
    // 1.3.2 (user request): where AI fill can run, its base model and Python are one more tick of Install selected,
    // never ticked by itself (about 23 GB). A computer where the setup is found already has no tick (the studio PC).
    f.gpus = std::vector<app::GpuFact>{{"NVIDIA GeForce RTX 4090", 24.0}};
    d->set_facts(f);
    if (auto* t = d->findChild<QCheckBox*>("checkTick_aifillSetup")) {
        EXPECT_TRUE(t->isEnabled());
        EXPECT_FALSE(t->isChecked());
        t->setChecked(true);
        EXPECT_TRUE(d->findChild<QPushButton*>("checkInstall")->isEnabled());
        EXPECT_TRUE(d->findChild<QPushButton*>("checkInstall")->text().startsWith("Install selected ("));
        t->setChecked(false);   // not installed here: that would run the real setup
    }
    d->accept();
    EXPECT_EQ(QSettings().value("check/seenVersion").toString(), QCoreApplication::applicationVersion());
    QSettings().clear();
}

TEST(AppModels, TheIndexIsReadSafely) {
    QTemporaryDir tmp;
    const QByteArray good = served_index(tmp.path() + "/src", "{}", QByteArray(5000, 'x'));
    QString why;
    auto m = app::parse_model_index(good, &why);
    ASSERT_TRUE(m) << why.toStdString();
    ASSERT_EQ(m->size(), 1u);
    EXPECT_EQ((*m)[0].size(), 5002);
    EXPECT_EQ((*m)[0].files[1].path, "sub/weights.bin");
    EXPECT_FALSE(app::parse_model_index("not json", &why));
    EXPECT_FALSE(app::parse_model_index(R"({"version": 2, "models": []})", &why));
    EXPECT_TRUE(why.contains("update RUDRA"));
    // An entry with a path out of its folder, or a bad checksum, is left out.
    for (const char* bad : {R"("path": "../evil")", R"("path": "/abs")", R"("path": "a\\b")"}) {
        const QString j = QStringLiteral(R"({"version":1,"models":[{"id":"x","files":[{%1,"url":"https://a/b","size":3,"sha256":"%2"}]}]})")
                              .arg(QString::fromLatin1(bad), QString(64, 'a'));
        auto r = app::parse_model_index(j.toUtf8());
        ASSERT_TRUE(r);
        EXPECT_TRUE(r->empty()) << bad;
    }
    auto r = app::parse_model_index(R"({"version":1,"models":[{"id":"x","files":[{"path":"a","url":"http://a/b","size":3,"sha256":"00"}]}]})");
    ASSERT_TRUE(r);
    EXPECT_TRUE(r->empty());   // plain http, short checksum
    EXPECT_EQ(app::human_size(2100000000), "2.1 GB");
    EXPECT_EQ(app::human_size(1500000), "1.5 MB");
}

TEST(AppModels, ADownloadIsCheckedThenInstalledAndAPartIsNeverUsed) {
    QSettings().clear();
    QTemporaryDir tmp;
    const QByteArray weights(300000, 'w');
    const QByteArray index = served_index(tmp.path() + "/src", R"({"name":"demo"})", weights);
    QFile idx(tmp.path() + "/models.json");
    ASSERT_TRUE(idx.open(QIODevice::WriteOnly));
    idx.write(index);
    idx.close();
    QNetworkAccessManager net;
    QObject owner;
    app::ModelDownloads md(&net, &owner);
    md.set_root(tmp.path() + "/models");
    int changes = 0;
    md.listen(&owner, [&] { ++changes; });
    md.fetch_index(QUrl::fromLocalFile(tmp.path() + "/models.json").toString());
    ASSERT_TRUE(wait_for([&] { return !md.fetching(); }));
    ASSERT_EQ(md.models().size(), 1u) << md.index_status().toStdString();
    EXPECT_EQ(md.state("demo"), app::InstallState::NotInstalled);
    // A stale .part from an earlier try: replaced, never trusted.
    QDir().mkpath(tmp.path() + "/models/demo_pkg/sub");
    {
        QFile part(tmp.path() + "/models/demo_pkg/sub/weights.bin.part");
        part.open(QIODevice::WriteOnly);
        part.write(QByteArray(1000, 'z'));
    }
    EXPECT_EQ(md.state("demo"), app::InstallState::Partial);
    QString folder;
    md.installed = [&](const app::RemoteModel&, const QString& f) { folder = f; };
    ASSERT_TRUE(md.download("demo"));
    QString why;
    EXPECT_FALSE(md.download("demo", &why));   // one at a time
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    EXPECT_EQ(md.error("demo"), "");
    EXPECT_EQ(md.state("demo"), app::InstallState::Installed);
    EXPECT_EQ(QDir(folder).absolutePath(), QDir(tmp.path() + "/models/demo_pkg").absolutePath());
    QFile got(tmp.path() + "/models/demo_pkg/sub/weights.bin");
    ASSERT_TRUE(got.open(QIODevice::ReadOnly));
    EXPECT_EQ(got.readAll(), weights);
    EXPECT_FALSE(QFileInfo::exists(tmp.path() + "/models/demo_pkg/sub/weights.bin.part"));
    EXPECT_TRUE(QFileInfo::exists(tmp.path() + "/models/demo_pkg/.rudra-download.json"));
    EXPECT_GT(changes, 2);
    QSettings().clear();
}

// 11 Nov 2026: RUDRA ACES 2's 2.0 weights are exactly as long as 1.0's, and "already here" was
// decided by size. An update in place kept the old weights under the new manifest: the Welcome said
// "its files do not check" while Model packages said "Installed and checked", with no Download.
TEST(AppModels, AnUpdateWithWeightsOfTheSameSizeFetchesThemAgain) {
    QSettings().clear();
    QTemporaryDir tmp;
    const QByteArray old_weights(4000, 'a'), new_weights(4000, 'b');
    QNetworkAccessManager net;
    QObject owner;
    app::ModelDownloads md(&net, &owner);
    md.set_root(tmp.path() + "/models");
    md.set_models(*app::parse_model_index(served_index(tmp.path() + "/src1", R"({"v":1})", old_weights)));
    ASSERT_TRUE(md.download("demo"));
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    ASSERT_EQ(md.state("demo"), app::InstallState::Installed);
    // The list now names other weights of the same size (and a manifest of another size).
    md.set_models(*app::parse_model_index(served_index(tmp.path() + "/src2", R"({"v":22})", new_weights)));
    EXPECT_EQ(md.state("demo"), app::InstallState::Partial);   // not "Installed and checked"
    ASSERT_TRUE(md.download("demo"));
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    EXPECT_EQ(md.error("demo"), "");
    EXPECT_EQ(md.state("demo"), app::InstallState::Installed);
    QFile got(tmp.path() + "/models/demo_pkg/sub/weights.bin");
    ASSERT_TRUE(got.open(QIODevice::ReadOnly));
    EXPECT_EQ(got.readAll(), new_weights);
    QSettings().clear();
}

// 11 Nov 2026: the published list named both the files and their checksums, so the website alone
// decided what RUDRA downloaded and loaded. From that address a model is now offered only when
// every one of its files is among the checksums compiled into this RUDRA, over https.
TEST(AppModels, FromThePublishedListOnlyKnownModelsAreOffered) {
    const QString released_ts = "7082eb869d265d6e8c4fc209f7cac7e5dce2f40c10df5e73a889fb85efb9dbcc";   // RUDRA ACES 2, 2.0
    EXPECT_TRUE(app::is_known_model_file(released_ts));
    EXPECT_TRUE(app::is_known_model_file(released_ts.toUpper()));
    EXPECT_FALSE(app::is_known_model_file(QString(64, '0')));
    EXPECT_FALSE(app::is_known_model_file(""));
    auto model = [](const QString& id, const QString& url, const QString& sha) {
        app::RemoteModel m;
        m.id = id;
        m.folder = id;
        app::RemoteFile f;
        f.path = "rudra_g1.ts";
        f.url = url;
        f.size = 1037772;
        f.sha256 = sha;
        m.files.push_back(f);
        return m;
    };
    int left = -1;
    const auto kept = app::known_models({model("released", "https://huggingface.co/x/rudra_g1.ts", released_ts),
                                         model("swapped", "https://huggingface.co/x/rudra_g1.ts", QString(64, 'a')),
                                         model("not-https", "file:///tmp/rudra_g1.ts", released_ts)},
                                        &left);
    ASSERT_EQ(kept.size(), 1u);
    EXPECT_EQ(kept[0].id, "released");
    EXPECT_EQ(left, 2);
    // One unknown file among known ones leaves the whole model out.
    auto mixed = model("mixed", "https://huggingface.co/x/rudra_g1.ts", released_ts);
    mixed.files.push_back(mixed.files[0]);
    mixed.files[1].sha256 = QString(64, 'b');
    EXPECT_TRUE(app::known_models({mixed}).empty());
    // The setting can point elsewhere; the compiled-in address does not move with it.
    QSettings().setValue("models/indexUrl", "https://example.invalid/models.json");
    EXPECT_EQ(app::published_model_index_url(), "https://www.fxtdstudios.com/rudra-docs/models.json");
    EXPECT_NE(app::default_model_index_url(), app::published_model_index_url());
    QSettings().clear();
}

TEST(AppModels, AFileThatFailsItsChecksumIsDeletedAndSaysSo) {
    QSettings().clear();
    QTemporaryDir tmp;
    const QByteArray index = served_index(tmp.path() + "/src", "{}", QByteArray(4000, 'w'), QString(64, '0'));
    QNetworkAccessManager net;
    QObject owner;
    app::ModelDownloads md(&net, &owner);
    md.set_root(tmp.path() + "/models");
    md.set_models(*app::parse_model_index(index));
    ASSERT_TRUE(md.download("demo"));
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    EXPECT_TRUE(md.error("demo").contains("checksum")) << md.error("demo").toStdString();
    EXPECT_NE(md.state("demo"), app::InstallState::Installed);
    EXPECT_FALSE(QFileInfo::exists(tmp.path() + "/models/demo_pkg/sub/weights.bin"));
    EXPECT_FALSE(QFileInfo::exists(tmp.path() + "/models/demo_pkg/sub/weights.bin.part"));
    // Discard: the parts that are left go.
    md.cancel("demo");
    EXPECT_EQ(md.error("demo"), "");
    QSettings().clear();
}

TEST(AppModels, TheModelWindowListsDownloadsAndSimpleOffersOne) {
    QSettings().clear();
    QTemporaryDir tmp;
    QSettings().setValue("models/indexUrl", QUrl::fromLocalFile(tmp.path() + "/none.json").toString());
    app::MainWindow w(false);
    w.set_model_roots({std::filesystem::path(tmp.path().toStdString()) / "roots"});
    auto* md = w.model_downloads();
    md->set_root(tmp.path() + "/models");
    md->set_models(*app::parse_model_index(served_index(tmp.path() + "/src", "{}", QByteArray(100000, 'w'))));
    w.open_model_manager();
    auto* dlg = find<app::ModelManager>(w, "modelManager");
    ASSERT_NE(dlg, nullptr);
    ASSERT_TRUE(wait_for([&] { return !md->fetching(); }));
    md->set_models(*app::parse_model_index(served_index(tmp.path() + "/src", "{}", QByteArray(100000, 'w'))));
    auto* get = dlg->findChild<QPushButton*>("dlGet:demo");
    ASSERT_NE(get, nullptr);
    EXPECT_EQ(get->text(), "Download");
    EXPECT_TRUE(dlg->findChild<QLabel*>("dlTitle:demo")->text().contains("PREVIEW"));
    EXPECT_TRUE(dlg->findChild<QLabel*>("dlSub:demo")->text().contains("Apache-2.0"));
    get->click();
    ASSERT_TRUE(wait_for([&] { return md->state("demo") == app::InstallState::Installed && md->active().isEmpty(); }));
    QApplication::processEvents();
    EXPECT_NE(dlg->findChild<QPushButton*>("dlShow:demo"), nullptr);
    EXPECT_NE(dlg->findChild<QPushButton*>("dlUse:demo"), nullptr);
    // The download's folder is a model folder now.
    const auto roots = w.model_roots();
    EXPECT_NE(std::find(roots.begin(), roots.end(), std::filesystem::path((tmp.path() + "/models").toStdU16String())), roots.end());
    dlg->close();
    // Simple, no learned model here: Look offers the download.
    w.resize(1600, 1000);
    w.show();
    w.set_workspace("simple");
    QApplication::processEvents();
    auto* offer = w.findChild<QPushButton*>("lookDownload");
    ASSERT_NE(offer, nullptr);
    EXPECT_TRUE(offer->isVisible());
    EXPECT_TRUE(w.findChild<QLabel*>("lookWaiting")->text().contains("optional download"));
    QSettings().clear();
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(AppAbout, TheVersionTheMachineAndTheLinks) {
    QSettings().clear();
    app::MainWindow w(false);
    w.run("about");
    ASSERT_NE(w.sheet(), nullptr);
    EXPECT_EQ(w.sheet()->objectName(), "aboutDialog");
    EXPECT_EQ(w.sheet()->windowTitle(), "About RUDRA");
    auto* site = w.sheet()->findChild<QPushButton*>("aboutWebsite");
    ASSERT_NE(site, nullptr);
    EXPECT_EQ(site->toolTip(), "https://www.fxtdstudios.com");
    EXPECT_TRUE(site->text().startsWith("www.fxtdstudios.com"));
    for (const char* id : {"aboutGuide", "aboutNotes", "aboutLicences", "aboutIssue", "aboutUpdates", "aboutCopy", "aboutClose"})
        EXPECT_NE(w.sheet()->findChild<QPushButton*>(id), nullptr) << id;
    auto* discord = w.sheet()->findChild<QPushButton*>("aboutDiscord");   // 1.2.8
    ASSERT_NE(discord, nullptr);
    EXPECT_EQ(discord->toolTip(), "https://discord.gg/C7aTNFhJeP");
    EXPECT_TRUE(discord->text().startsWith("Join our Discord"));
    EXPECT_TRUE(w.sheet()->findChild<QLabel*>("aboutCopyright")->text().contains("GNU AGPL-3.0"));
    // 1.2.9: no link's text is cut off (the Licences line ended "third part" in 1.2.8). The style's
    // padding is 12 px a side.
    w.sheet()->show();
    QApplication::processEvents();
    for (auto* b : w.sheet()->findChildren<QPushButton*>()) {
        if (b->property("role").toString() != "about-link") continue;
        const QFontMetrics fm(b->font());
        for (const QString& line : b->text().split('\n'))
            EXPECT_LE(fm.horizontalAdvance(line) + 24, b->width()) << b->objectName().toStdString() << ": " << line.toStdString();
    }
    w.sheet()->findChild<QPushButton*>("aboutCopy")->click();
    EXPECT_EQ(last_log(w), "About details copied");
    w.sheet()->findChild<QPushButton*>("aboutClose")->click();
    QApplication::processEvents();
    EXPECT_TRUE(w.sheet() == nullptr || !w.sheet()->isVisible());
    QSettings().clear();
}

#endif  // RUDRA_HAVE_STILL_DECODE (uses decode_dir / last_log)
// Open… takes movies too (29 Oct 2026): every movie the reader opens is in the filter.
TEST(AppOpen, TheOpenDialogOffersMoviesAndStills) {
    const QString f = app::open_file_filter();
    for (const char* s : {"*.mov", "*.mp4", "*.mxf", "*.mkv", "*.png", "*.jpg", "*.tif", "*.exr", "*.rudra"}) {
        if (QString(s) == "*.exr") continue;   // EXR is an output, not an SDR source
        EXPECT_TRUE(f.contains(s)) << s;
    }
    EXPECT_TRUE(f.startsWith("Stills and movies ("));
    EXPECT_TRUE(f.contains(";;Movies ("));
    EXPECT_TRUE(f.contains(";;All files (*)"));
}

// ---------------------------------------------------------------------------
// The AI fill v3 (30 Oct 2026): the artist's highlight brightness offset.
// ---------------------------------------------------------------------------
TEST(GenFill, TheArtistsBrightnessOffsetReachesTheFill) {
    app::GenFillSetup s{"/py", "/repo", "/models/wan", "/runs/lora.safetensors"};
    app::GenFillOptions o;
    EXPECT_FALSE(app::genfill_arguments(s, o, "m", "o").contains("--brightness-offset"));   // 0 = the estimate
    o.brightness = -0.75;
    const QStringList a = app::genfill_arguments(s, o, "m", "o");
    const qsizetype i = a.indexOf("--brightness-offset");
    ASSERT_GE(i, 0);
    EXPECT_EQ(a[i + 1], "-0.75");
    app::DeliverChoice c;
    c.ai.brightness = 9.0;
    EXPECT_DOUBLE_EQ(app::deliver_fit(c, true, false, false).ai.brightness, 3.0);   // clamped to +-3 stops
    QSettings().clear();
    app::MainWindow w(false);
    w.set_deliver("ai_brightness", "1.25");
    EXPECT_DOUBLE_EQ(w.deliver_choice().ai.brightness, 1.25);
    EXPECT_DOUBLE_EQ(QSettings().value("deliver/aiBrightness").toDouble(), 1.25);
    w.set_deliver("ai_brightness", "7");                                               // refused: out of range
    EXPECT_DOUBLE_EQ(w.deliver_choice().ai.brightness, 1.25);
    auto* bs = w.findChild<QDoubleSpinBox*>("deliverAiBrightness");
    ASSERT_NE(bs, nullptr);
    bs->setValue(-0.5);
    EXPECT_DOUBLE_EQ(w.deliver_choice().ai.brightness, -0.5);
    QSettings().clear();
}

// RUDRA 1.1 priority 2 (5 Nov 2026): prompt strength, detail strength and the
// reconstruction region reach the fill; their defaults leave the command line as it was.
TEST(GenFill, PromptStrengthDetailAndRegionReachTheFill) {
    app::GenFillSetup s{"/py", "/repo", "/models/wan", "/runs/lora.safetensors"};
    app::GenFillOptions o;
    const QStringList plain = app::genfill_arguments(s, o, "m", "o");
    for (const char* f : {"--prompt-strength", "--shape-gain", "--region"}) EXPECT_FALSE(plain.contains(f)) << f;
    o.prompt_strength = 1.5;
    o.shape_gain = 0.5;
    o.region_json = R"({"band":true})";
    const QStringList a = app::genfill_arguments(s, o, "m", "o");
    EXPECT_EQ(a[a.indexOf("--prompt-strength") + 1], "1.5");
    EXPECT_EQ(a[a.indexOf("--shape-gain") + 1], "0.5");
    EXPECT_EQ(a[a.indexOf("--region") + 1], R"({"band":true})");
    app::DeliverChoice c;
    c.ai.prompt_strength = 9.0;
    c.ai.shape_gain = -1.0;
    const auto fit = app::deliver_fit(c, true, false, false);
    EXPECT_DOUBLE_EQ(fit.ai.prompt_strength, 2.0);
    EXPECT_DOUBLE_EQ(fit.ai.shape_gain, 0.0);
    QSettings().clear();
    app::MainWindow w(false);
    w.set_deliver("ai_prompt_strength", "1.25");
    EXPECT_DOUBLE_EQ(w.deliver_choice().ai.prompt_strength, 1.25);
    w.set_deliver("ai_prompt_strength", "3");                                         // refused: out of range
    EXPECT_DOUBLE_EQ(w.deliver_choice().ai.prompt_strength, 1.25);
    EXPECT_TRUE(w.deliver_effective().ai.region_json.isEmpty());                      // no region: none sent
    QSettings().clear();
}

// RUDRA 1.1, the workflow gaps (5 Nov 2026): the AI fill on the analytic route, the four analytic
// containers, and the region's histogram and viewer switch on the Reconstruct card.
TEST(AppRegion, AnalyticRangeExportOnFootage) {
    const auto input=qEnvironmentVariable("RUDRA_RANGE_TEST_FRAME");
    if(input.isEmpty()) GTEST_SKIP() << "Set RUDRA_RANGE_TEST_FRAME to a decoded SDR still";
    auto still=decode_sdr_file(std::filesystem::path(input.toStdU16String()));
    ASSERT_TRUE(still) << still.error().message;
    const auto dir=fresh_dir("studio-range-export");
    std::filesystem::create_directories(dir);
    for (int mode=0;mode<3;++mode) {
        MasterRequest q;
        q.analytic=true;
        q.container="rec709";
        q.exr_half=false;
        q.brackets=true;
        q.region.enabled=mode>0;
        q.region.band=mode==2;
        const std::string name="range"+std::to_string(mode);
        const auto& sdr=still->rgb;
        const auto result=publish_master(sdr,still->bits,analytic_fields_for(sdr,q),FrameScalars{},kAnalyticConstants,q,dir/(name+".exr"));
        ASSERT_TRUE(result)<<result.error().message;
        QFile report(QString::fromStdString((dir/(name+".json")).string()));
        ASSERT_TRUE(report.open(QIODevice::ReadOnly));
        const auto j=QJsonDocument::fromJson(report.readAll()).object();
        EXPECT_EQ(j.contains("reconstruction_region"),mode>0);
        const int delta=j["brackets"].toObject()["preview_vs_export"].toObject()["max_code_delta"].toInt(-1);
        std::cout<<"Range mode "<<mode<<" preview vs export max code delta "<<delta<<std::endl;
        EXPECT_EQ(delta,0);
    }
    std::filesystem::remove_all(dir);
}

TEST(AppRegion, StudioRangeControlsAndProject) {
    QSettings().clear();
    app::MainWindow w(false);
    w.apply_studio_style();
    w.set_workspace("full");
    w.resize(1280,720);
    w.show();
    w.set_deliver("source","analytic");
    w.open_source(QString::fromStdString((decode_dir() / "bmp24.bmp").string()));
    ASSERT_TRUE(wait_for([&]{return w.region_sdr()!=nullptr;}));
    auto& session=w.session();
    auto r=session.grade.region;
    r.band=true;
    r.enabled=true;
    r.band_low=.36f;
    r.band_high=.72f;
    r.highlight_strength=.65f;
    r.shadow_strength=1.3f;
    session.region_input(r);
    QApplication::processEvents();
    const auto path=std::filesystem::temp_directory_path()/"studio-luma-test.rudra";
    auto saved=parse_project(project_json(project_from_session(session),path),path);
    ASSERT_TRUE(saved);
    EXPECT_EQ(saved->grade.region,r);
    EXPECT_EQ(w.master_request().region,r);
    auto* low=w.findChild<QSlider*>("regionBandLow");
    auto* high=w.findChild<QSlider*>("regionBandHigh");
    auto* pick=w.findChild<QPushButton*>("regionPick");
    auto* hist=w.findChild<QWidget*>("regionHistogram");
    ASSERT_TRUE(low && high && pick && hist);
    ASSERT_TRUE(hist->isVisible() && low->isVisible() && high->isVisible());
    low->setValue(85);
    EXPECT_EQ(low->value(),71);
    EXPECT_EQ(high->value(),72);
    session.region_input(r);
    high->setValue(12);
    EXPECT_EQ(low->value(),36);
    EXPECT_EQ(high->value(),37);
    session.region_input(r);
    QTest::mouseClick(hist,Qt::LeftButton,Qt::NoModifier,QPoint(hist->width()/4,16));
    EXPECT_NEAR(session.grade.region.band_low,.25f,.01);
    EXPECT_FLOAT_EQ(session.grade.region.band_high,.72f);
    QTest::mouseClick(hist,Qt::LeftButton,Qt::NoModifier,QPoint(9*hist->width()/10,16));
    EXPECT_NEAR(session.grade.region.band_high,.90f,.01);
    session.region_input(r);
    pick->click();
    EXPECT_TRUE(pick->text().startsWith("Click"));
    session.set_region_enabled(false);
    EXPECT_FALSE(pick->text().startsWith("Click"));
    w.region_picked(2,2);
    EXPECT_FALSE(session.grade.region.enabled);
    EXPECT_FALSE(w.master_request().region.enabled);
    auto off=parse_project(project_json(project_from_session(session),path),path);
    ASSERT_TRUE(off);
    r.enabled=false;
    EXPECT_EQ(off->grade.region,r);
    session.set_region_enabled(true);
    pick->click();
    QTest::keyClick(&w,Qt::Key_Escape);
    EXPECT_FALSE(pick->text().startsWith("Click"));
    pick->click();
    w.show_tab("deliver");
    EXPECT_FALSE(pick->text().startsWith("Click"));
    QSettings().clear();
}

TEST(Gaps, AnalyticFillContainersAndTheRegionCard) {
    app::DeliverChoice c;
    c.output = "still";
    c.image = "exr32";
    c.gamut = "ap0";
    EXPECT_TRUE(app::ai_fill_possible(c, false));       // analytic ACES 2065-1: the fill reads AP0
    c.gamut = "linear";
    EXPECT_FALSE(app::ai_fill_possible(c, false));      // Rec.2020 linear: it would be read as AP1
    c.gamut = "ap0";
    c.output = "movie";
    EXPECT_FALSE(app::ai_fill_possible(c, false));
    c.output = "still";
    for (const char* g : {"acescg", "rec709", "linear", "ap0"}) {
        c.gamut = g;
        EXPECT_EQ(app::deliver_fit(c, false, false, false).gamut, QString(g)) << g;   // kept on the analytic route
    }
    QSettings().clear();
    app::MainWindow w(false);
    w.set_deliver("source", "analytic");
    w.set_deliver("gamut", "rec709");
    EXPECT_EQ(w.deliver_effective().gamut, "rec709");
    w.set_deliver("gamut", "acescg");
    EXPECT_EQ(w.deliver_effective().gamut, "acescg");
    ASSERT_NE(w.findChild<QWidget*>("regionHistogram"), nullptr);
    ASSERT_NE(w.findChild<QWidget*>("regionShow"), nullptr);
    QSettings().clear();
}

// RUDRA 1.1 (5 Nov 2026): Suggest a prompt: the command line and the JSON rudra.genfill.prompts prints
// (this string is its real output for a synthetic sunset, trimmed to two presets).
TEST(GenFill, PromptSuggestionsAreReadBack) {
    app::GenFillSetup s{"/py", "/repo", "/models/wan", "/runs/v3/rudra_genfill.safetensors"};
    app::GenFillOptions o;
    o.tau_high = 245;
    const QStringList a = app::genfill_suggest_arguments(s, o, {"/tmp/f.png"});
    EXPECT_EQ(a.mid(0, 4), (QStringList{"-m", "rudra.genfill.prompts", "suggest", "/tmp/f.png"}));
    EXPECT_EQ(QDir::fromNativeSeparators(a[a.indexOf("--cache") + 1]), "/runs/v3/prompt_cache");
    EXPECT_EQ(a[a.indexOf("--tau-high") + 1], "245");
    EXPECT_FALSE(a.contains("--describe"));   // 1.2.6: the quiet run at a preview's start does not describe
    const QStringList d = app::genfill_suggest_arguments(s, o, {"/tmp/f.png"}, true);
    EXPECT_EQ(d[d.indexOf("--describe") + 1], "auto");
    {
        const auto shot = app::parse_prompt_suggestions(
            R"({"ok": true, "clipped_fraction": 0.01, "describe_error": "OSError: no network", "suggestions": [{"id": "shot", "label": "From this shot", "text": "bright hazy sky, soft even white light, seen through an open cargo door", "region": "highlight", "reason": "Florence-2: ...", "cached": false}], "presets": []})");
        ASSERT_TRUE(shot.has_value());
        EXPECT_EQ(shot->suggested.front().label, "From this shot");
        EXPECT_EQ(shot->describe_error, "OSError: no network");
    }
    const QByteArray out =
        "a warning line\n"
        R"({"clipped_fraction": 0.0531, "suggestions": [{"id": "sun_disc", "label": "Sun", "text": "warm sun disc with a soft halo and a smooth glow", "region": "highlight", "score": 0.031, "reason": "a small round clipped area (3.11%), warm around it", "cached": false}], "ok": true, "presets": [{"id": "sky_blue", "label": "Clear blue sky", "text": "clear blue sky, smooth gradient toward the horizon, soft high clouds", "region": "highlight", "cached": true}, {"id": "shadow_detail", "label": "Shadow detail", "text": "dark shadow detail, soft texture, low light", "region": "shadow", "cached": false}]})";
    QString why;
    const auto r = app::parse_prompt_suggestions(out, &why);
    ASSERT_TRUE(r.has_value()) << why.toStdString();
    ASSERT_EQ(r->suggested.size(), 1u);
    EXPECT_EQ(r->suggested[0].id, "sun_disc");
    EXPECT_EQ(r->suggested[0].reason, "a small round clipped area (3.11%), warm around it");
    ASSERT_EQ(r->presets.size(), 2u);
    EXPECT_TRUE(r->presets[0].cached);
    EXPECT_EQ(r->presets[1].region, "shadow");
    EXPECT_FALSE(app::parse_prompt_suggestions(R"({"ok": false, "error": "ValueError: cannot read x"})", &why));
    EXPECT_EQ(why, "ValueError: cannot read x");
    EXPECT_FALSE(app::parse_prompt_suggestions("Traceback (most recent call last):", &why));
    app::MainWindow w(false);
    ASSERT_NE(w.findChild<QPushButton*>("deliverAiSuggest"), nullptr);
}

// 12 Nov 2026: AI fill v4, region re-render, experimental and off by default. On, the fill runs the
// amended inference of 11 Nov exactly (its own thresholds and finish), from the shot's source, and
// v3's controls are not sent.
// ---- 1.3 (23 Nov 2026): disk, time and a busy GPU before an AI fill (09V ran out of disk at frame 22) ----
TEST(BatchSheet, AnEditedWaitingShotInvalidatesTheWorkerCheck) {
    QSettings().clear();
    const auto root = aces_tmp("batch_check_edit");
    QSettings().setValue("batch/file", app::from_path(root / "queue.json"));
    app::MainWindow w(false);
    auto& queue = w.batch_queue();
    const auto ids = queue.add({{"shot", "movie", {root / "shot.mov"}}}, {}, app::from_path(root), 1001);
    ASSERT_EQ(ids.size(), 1u);
    auto result = std::make_shared<std::optional<app::BatchPreflight>>();
    w.batch_check_async([result](const app::BatchPreflight& sheet) { *result = sheet; });
    // The worker's result is queued, so this edit happens before its callback regardless of timing.
    ASSERT_TRUE(queue.set_range(ids.front(), 10, 11));
    ASSERT_TRUE(wait_for([&] { return result->has_value(); }));
    EXPECT_FALSE(result->value().ok);
    ASSERT_FALSE(result->value().issues.empty());
    EXPECT_EQ(result->value().issues.front().kind, "changed");
}

TEST(BatchSheet, ADriveTooSmallRefusesAndTheRestIsSaid) {
    // 1.5 (PLAN_1_4_BATCH step 5): the sheet before a batch.
    constexpr qint64 GiB = 1024LL * 1024 * 1024;
    app::BatchPreflightItem a;   // 100 frames of 1920 x 1080 EXR float, ZIP
    a.title = "SH010";
    a.name = "SH010";
    a.drive = "R:/";
    a.frames = 100;
    a.width = 1920;
    a.height = 1080;
    a.bytes_per_pixel = 12.0 * 0.7;
    a.source_display = "bt1886";
    app::BatchPreflightItem b = a;   // the same with the AI fill, already in the render folder
    b.title = b.name = "SH020";
    b.ai_fill = true;
    b.name_taken = true;
    app::BatchPreflightItem c;   // a movie with no range: not measured
    c.title = c.name = "clip.mov";
    c.drive = "R:/";
    c.source_display = "srgb";
    c.suggested_display = "bt1886";
    const std::vector<app::BatchPreflightItem> items{a, b, c};
    const app::BatchPreflight ok = app::batch_preflight(items, {{"R:/", 500 * GiB}}, 2, 3.0);
    EXPECT_TRUE(ok.ok);
    EXPECT_EQ(ok.jobs, 3);
    EXPECT_EQ(ok.frames, 200);
    const double px = 100.0 * 1920 * 1080;
    EXPECT_NEAR(ok.need_gb, (2 * px * 8.4 * 1.1 + px * app::kGenFillBytesPerPixel * 1.1 + 0.5 * GiB) / GiB, 1e-6);
    EXPECT_NEAR(ok.minutes, 200 * 3.0 / 60.0 + 2.0 + 100 * app::kGenFillSecPerFrame / 60.0, 1e-9);
    auto has = [](const app::BatchPreflight& p, const char* kind) {
        return std::any_of(p.issues.begin(), p.issues.end(), [&](const app::BatchPreflightIssue& i) { return i.kind == kind; });
    };
    EXPECT_TRUE(has(ok, "name"));
    EXPECT_TRUE(has(ok, "display"));
    EXPECT_TRUE(has(ok, "unknown"));
    EXPECT_FALSE(has(ok, "gpu"));
    EXPECT_FALSE(has(ok, "disk"));
    const QString text = app::batch_preflight_text(ok);
    EXPECT_TRUE(text.startsWith("3 shot(s), 200 frame(s)")) << text.toStdString();
    EXPECT_TRUE(text.contains("SH020")) << text.toStdString();
    EXPECT_TRUE(text.contains("clip.mov: Source display is sRGB, its tags suggest BT.1886")) << text.toStdString();
    // A drive too small refuses, and says so first; a busy GPU is said.
    const app::BatchPreflight full = app::batch_preflight(items, {{"R:/", 2 * GiB}}, 85, 3.0);
    EXPECT_FALSE(full.ok);
    ASSERT_FALSE(full.issues.empty());
    EXPECT_EQ(full.issues.front().kind, "disk");
    EXPECT_TRUE(full.issues.front().blocking);
    EXPECT_TRUE(has(full, "gpu"));
    // Free space not known: nothing refused. A missing source is said, not refused (it fails on its own).
    app::BatchPreflightItem gone = a;
    gone.missing_source = true;
    const app::BatchPreflight unknown = app::batch_preflight({gone}, {{"R:/", -1}}, -1);
    EXPECT_TRUE(unknown.ok);
    EXPECT_TRUE(has(unknown, "missing"));
    EXPECT_NEAR(unknown.minutes, 100 * app::kBatchMasterSecPerFrame / 60.0, 1e-9);
    // 1.5: the fill's kept master layer is counted; stills in a MOV batch are said before the run (not refused).
    app::BatchPreflightItem layered = b;
    layered.master_layer_bytes_per_pixel = 12.0 * 0.7;
    const app::BatchPreflight with_layer = app::batch_preflight({layered}, {{"R:/", 500 * GiB}}, 2, 3.0);
    EXPECT_NEAR(with_layer.need_gb,
                (px * 8.4 * 1.1 + px * (app::kGenFillBytesPerPixel + 8.4) * 1.1 + 0.5 * GiB) / GiB, 1e-6);
    std::vector<app::BatchPreflightItem> stills;
    for (int i = 0; i < 7; ++i) {
        app::BatchPreflightItem s1 = a;
        s1.title = s1.name = QStringLiteral("still%1.png").arg(i);
        s1.frames = 1;
        s1.movie_as_still = true;
        stills.push_back(s1);
    }
    const app::BatchPreflight mixed = app::batch_preflight(stills, {{"R:/", 500 * GiB}}, 2, 3.0);
    EXPECT_TRUE(mixed.ok);
    EXPECT_TRUE(has(mixed, "still"));
    const QString st = app::batch_preflight_text(mixed);
    EXPECT_TRUE(st.contains("7 shot(s) are single stills")) << st.toStdString();
    EXPECT_TRUE(st.contains("and 2 more")) << st.toStdString();
}

TEST(BatchSheet, WhatAJobWritesPerPixel) {
    app::BatchJob j;
    j.shot = app::BatchShot{"SH010", "sequence", {"a.1001.png", "a.1002.png"}};
    j.choice.output = "sequence";
    j.choice.image = "exr32";
    j.choice.gamut = "acescg";   // ACES 2065-1 is half on the learned route (ST 2065-4)
    j.choice.exr_compression = "none";
    EXPECT_DOUBLE_EQ(app::batch_output_bytes_per_pixel(j), 12.0);
    j.choice.gamut = "ap0";
    EXPECT_DOUBLE_EQ(app::batch_output_bytes_per_pixel(j), 6.0);
    j.choice.image = "exr16";
    EXPECT_DOUBLE_EQ(app::batch_output_bytes_per_pixel(j), 6.0);
    j.choice.exr_compression = "zip";
    EXPECT_LT(app::batch_output_bytes_per_pixel(j), 6.0);
    j.choice.image = "dpx10";
    EXPECT_GT(app::batch_output_bytes_per_pixel(j), 0.0);
}

TEST(BatchPresets, BuiltInAndSavedPresets) {
    // 1.5 (PLAN_1_4_BATCH step 4).
    const auto builtin = app::batch_builtin_presets();
    ASSERT_GE(builtin.size(), 5u);
    for (const auto& p : builtin) {
        EXPECT_TRUE(p.builtin);
        EXPECT_EQ(p.choice.source, "aces");
        EXPECT_NE(p.choice.output, "still") << p.name.toStdString();   // a batch renders ranges
    }
    EXPECT_TRUE(std::any_of(builtin.begin(), builtin.end(), [](const app::BatchPreset& p) { return p.choice.ai_fill; }));
    EXPECT_TRUE(std::any_of(builtin.begin(), builtin.end(), [](const app::BatchPreset& p) { return p.choice.codec == "hevc10"; }));
    app::DeliverChoice mine;
    mine.output = "sequence";
    mine.image = "exr32";
    mine.size = "uhd";
    mine.exr_compression = "dwaa";
    QJsonArray saved = app::batch_preset_saved({}, "  Client UHD  ", &mine);
    ASSERT_EQ(saved.size(), 1);
    saved = app::batch_preset_saved(saved, builtin.front().name, &mine);   // cannot hide a built-in one
    auto all = app::batch_presets(saved);
    EXPECT_EQ(all.size(), builtin.size() + 1);
    EXPECT_EQ(all.back().name, "Client UHD");
    EXPECT_FALSE(all.back().builtin);
    EXPECT_EQ(all.back().choice.size, "uhd");
    EXPECT_EQ(all.back().choice.exr_compression, "dwaa");
    EXPECT_EQ(all.back().choice.source, "aces");
    mine.size = "hd";   // saving again under the same name replaces it
    saved = app::batch_preset_saved(saved, "Client UHD", &mine);
    all = app::batch_presets(saved);
    EXPECT_EQ(all.back().choice.size, "hd");
    saved = app::batch_preset_saved(saved, "Client UHD", nullptr);   // removed
    EXPECT_EQ(app::batch_presets(saved).size(), builtin.size());
}

TEST(GenFill, ThePreflightRefusesAShortDiskAndWarnsOfABusyGpu) {
    constexpr qint64 GiB = 1024LL * 1024 * 1024;
    // 09V: 97 frames at 1920 x 1080 wrote 4.2 GB.
    const app::GenFillPreflight ok = app::genfill_preflight(97, 1920, 1080, 22 * GiB, 0.0, 3, 500);
    EXPECT_TRUE(ok.ok);
    EXPECT_NEAR(ok.need_gb, 4.6, 0.3);
    EXPECT_NEAR(ok.minutes, 2.0 + 97 * app::kGenFillSecPerFrame / 60.0, 1e-9);
    EXPECT_FALSE(ok.gpu_busy);
    EXPECT_TRUE(ok.text.contains("97 frame(s)")) << ok.text.toStdString();
    const app::GenFillPreflight full = app::genfill_preflight(97, 1920, 1080, 1 * GiB, 0.0, 3, 500);
    EXPECT_FALSE(full.ok);
    EXPECT_TRUE(full.text.startsWith("AI fill not started")) << full.text.toStdString();
    const app::GenFillPreflight busy = app::genfill_preflight(97, 1920, 1080, 22 * GiB, 13.0 * 60 / 97, 85, 9000);
    EXPECT_TRUE(busy.ok);
    EXPECT_TRUE(busy.gpu_busy);
    EXPECT_TRUE(busy.text.contains("GPU is already in use")) << busy.text.toStdString();
    EXPECT_NEAR(busy.minutes, 15.0, 1e-6);   // this machine's measured speed
    const app::GenFillPreflight unknown = app::genfill_preflight(10, 640, 360, -1, 0.0, -1, -1);
    EXPECT_TRUE(unknown.ok);   // nothing known: never refused
    EXPECT_FALSE(unknown.gpu_busy);
}

TEST(GenFill, RegionRerenderIsOptInAndRunsAsTested) {
    app::GenFillSetup s{"/py", "/repo", "/models/wan", "/runs/v4.safetensors"};
    app::GenFillOptions o;
    EXPECT_FALSE(app::genfill_arguments(s, o, "m", "o").contains("--region-rerender"));
    {   // 1.5 row 60: a region fill's setup runs with the region fill's arguments, whatever saved options say
        app::GenFillSetup rs = s;
        rs.rerender = true;
        EXPECT_TRUE(app::genfill_arguments(rs, o, "m", "o").contains("--region-rerender"));
    }
    o.rerender = true;
    o.source = "D:/video/09V.mp4";
    o.tau_high = 250;       // v3's own controls: not what v4 runs with
    o.brightness = 1.5;
    o.focus_region = true;
    o.fallback = true;
    QStringList a = app::genfill_arguments(s, o, "m", "o");
    auto after = [&a](const char* flag) { return a.value(a.indexOf(flag) + 1); };
    EXPECT_TRUE(a.contains("--region-rerender"));
    EXPECT_EQ(after("--source"), "D:/video/09V.mp4");
    EXPECT_EQ(after("--condition"), "bt1886");
    EXPECT_EQ(after("--tau-high"), "240");
    EXPECT_EQ(after("--tau-low"), "-1");
    EXPECT_EQ(after("--feather"), "8");
    EXPECT_EQ(after("--brightness-model"), "none");
    EXPECT_EQ(after("--rerender-hue"), "source");
    EXPECT_EQ(after("--rerender-colour"), "0.3");
    EXPECT_EQ(after("--rerender-level"), "3.3");
    EXPECT_EQ(after("--rerender-smooth"), "0.8");
    EXPECT_EQ(after("--rerender-dip"), "0.3");   // 12 Nov 2026: no dark smudges beside a silhouette
    EXPECT_TRUE(a.contains("--rerender-independent"));   // 15 Nov 2026: as the v4.3 checks ran
    EXPECT_EQ(after("--rerender-calm"), "0.9");
    EXPECT_FALSE(a.contains("--rerender-align"));   // 1.2.8: tried on 09V, moved the horizon more than it saved
    EXPECT_TRUE(a.contains("--rerender-full-last"));   // 1.2.9: no short last window padded with copies (09V lamp, horizon)
    EXPECT_FALSE(a.contains("--rerender-follow"));     // 1.2.9: kept for the v5 checks, not the app's
    EXPECT_FALSE(a.contains("--rerender-steady"));         // 1.3 research (v5c): never the app's
    EXPECT_FALSE(a.contains("--rerender-hold-clipped"));   // 1.3: v5's finish only; v4.3 runs as in 1.2.9
    EXPECT_FALSE(a.contains("--rerender-still"));     // 12 Nov 2026: tried on water, cost 09V its structure: off
    EXPECT_FALSE(a.contains("--source-start"));
    EXPECT_FALSE(a.contains("--brightness-offset"));
    EXPECT_FALSE(a.contains("--focus"));
    EXPECT_FALSE(a.contains("--fallback"));
    EXPECT_FALSE(a.contains("--prompt-highlight"));   // none given, none sent
    o.prompt_highlight = " overcast sky over the sea ";   // 12 Nov 2026: v4 takes the highlight prompt, not the shadow one
    o.prompt_shadow = "dark detail";
    a = app::genfill_arguments(s, o, "m", "o");
    EXPECT_EQ(after("--prompt-highlight"), "overcast sky over the sea");
    EXPECT_FALSE(a.contains("--prompt-shadow"));
    o.source_start = 36;   // a master of one frame, the 37th
    o.condition = "aces";
    a = app::genfill_arguments(s, o, "m", "o");
    EXPECT_EQ(after("--source-start"), "36");
    EXPECT_EQ(after("--condition"), "aces");
    QSettings().clear();
    {   // 1.2.6: v3 or region was a switch in the card. 1.5 final (7 Dec 2026, Ahmed): v3 is retired; the region fill is
        // the AI fill, the switch is gone, and a v3 asked for (a project, a script, an old setting) is the region fill.
        qunsetenv("RUDRA_GENFILL_V4");
        QSettings().setValue("deliver/aiRerender", false);   // an old setting
        app::MainWindow w(false);
        EXPECT_TRUE(w.deliver_choice().ai.rerender);
        EXPECT_EQ(w.findChild<QWidget*>("deliverAiVersion"), nullptr);
        w.set_deliver("ai_rerender", "0");
        EXPECT_TRUE(w.deliver_choice().ai.rerender);
        EXPECT_TRUE(QSettings().value("deliver/aiRerender").toBool());
    }
    QSettings().clear();
}

// 1.2.7 (multi-role review of 1.2.6): v4.3 can leave thin and small bright parts to the master,
// opt-in (v4.3 as its checks ran when off), and the frame line follows it.
TEST(GenFill, KeepDetailIsOptInAndReachesTheFill) {
    app::GenFillSetup s{"/py", "/repo", "/models/wan", "/runs/v4.safetensors"};
    app::GenFillOptions o;
    o.rerender = true;
    o.source = "D:/video/09V.mp4";
    EXPECT_FALSE(app::genfill_arguments(s, o, "m", "o").contains("--rerender-keep-detail"));
    o.rerender_keep_detail = true;
    EXPECT_TRUE(app::genfill_arguments(s, o, "m", "o").contains("--rerender-keep-detail"));
    o.rerender = false;   // v3 has no such switch
    EXPECT_FALSE(app::genfill_arguments(s, o, "m", "o").contains("--rerender-keep-detail"));
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_FALSE(w.deliver_choice().ai.rerender_keep_detail);
    auto* kd = w.findChild<QWidget*>("deliverAiKeepDetail");
    ASSERT_NE(kd, nullptr);
    w.set_deliver("ai_keep_detail", "1");
    EXPECT_TRUE(w.deliver_choice().ai.rerender_keep_detail);
    EXPECT_TRUE(QSettings().value("deliver/aiKeepDetail").toBool());
    QSettings().clear();
}

// 1.3 (23 Nov 2026): AI fill v5. Its LoRA is found by its SHA-256 and preferred over v4.3; a v5 setup adds the
// thin hold (--rerender-hold-clipped thin) and nothing else.
TEST(GenFill, AiFillV5IsFoundByItsShaAndTakesTheThinHold) {
    QSettings().clear();
    QTemporaryDir tmp;
    const QString path = QDir(tmp.path()).filePath("v5.safetensors");
    {
        QFile f(path);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write("not really a LoRA");
    }
    // The SHA-256 cache, as genfill_file_sha256 keeps it: this file stands for the v5 LoRA.
    const QFileInfo fi(path);
    const QString key = QStringLiteral("genfill/sha256_cache/") +
                        QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex());
    QSettings().setValue(key, QStringList{QString::number(fi.size()) + ":" + QString::number(fi.lastModified().toMSecsSinceEpoch()),
                                          QString::fromLatin1(app::kGenFillV5Sha256)});
    QSettings().setValue("genfill/loraV5", path);
    EXPECT_FALSE(app::genfill_v5_lora().empty());
    EXPECT_EQ(app::genfill_region_name(), "v5");
    EXPECT_TRUE(app::genfill_v4_missing_text().contains("AI fill v5")) << app::genfill_v4_missing_text().toStdString();
    app::GenFillSetup s{"/py", "/repo", "/models/wan", path.toStdString()};
    s.rerender = true;
    app::GenFillOptions o;
    o.rerender = true;
    o.source = "D:/video/09V.mp4";
    EXPECT_FALSE(app::genfill_arguments(s, o, "m", "o").contains("--rerender-hold-clipped"));   // v4.3: as 1.2.9
    s.v5 = true;
    QStringList a = app::genfill_arguments(s, o, "m", "o");
    ASSERT_TRUE(a.contains("--rerender-hold-clipped"));
    EXPECT_EQ(a.value(a.indexOf("--rerender-hold-clipped") + 1), "thin");
    EXPECT_TRUE(a.contains("--rerender-full-last"));
    EXPECT_EQ(a.value(a.indexOf("--rerender-calm") + 1), "0.9");
    EXPECT_FALSE(a.contains("--rerender-steady"));   // v5c's median: Porch failed
    // 1.3 (24 Nov 2026, research_genfill_v5e_20261124): the settled mix and the thin shape's stronger hold, both
    // routes; the learned master's cap and the mask at the first clipped frame on the learned route only.
    EXPECT_EQ(a.value(a.indexOf("--rerender-blend-still") + 1), "0.95");
    EXPECT_EQ(a.value(a.indexOf("--rerender-hold-calm") + 1), "0.95");
    EXPECT_FALSE(a.contains("--rerender-cap-master"));   // o.condition is the analytic route's
    EXPECT_FALSE(a.contains("--mask-first-frame"));
    o.condition = "aces";
    a = app::genfill_arguments(s, o, "m", "o");
    EXPECT_TRUE(a.contains("--rerender-cap-master"));
    EXPECT_TRUE(a.contains("--mask-first-frame"));
    EXPECT_EQ(a.value(a.indexOf("--rerender-blend-still") + 1), "0.95");
    s.v5 = false;   // v4.3 on the learned route runs as in 1.2.9
    a = app::genfill_arguments(s, o, "m", "o");
    EXPECT_FALSE(a.contains("--rerender-cap-master") || a.contains("--rerender-blend-still") || a.contains("--mask-first-frame"));
    s.v5 = true;
    o.condition = "bt1886";
    // 1.5 row 60: options saved with v3 no longer run v5's LoRA with v3's arguments: the setup is the region
    // fill, so the region fill and its hold run (v3 was retired on 7 Dec 2026).
    o.rerender = false;
    a = app::genfill_arguments(s, o, "m", "o");
    EXPECT_TRUE(a.contains("--region-rerender"));
    EXPECT_EQ(a.value(a.indexOf("--rerender-hold-clipped") + 1), "thin");
    QSettings().clear();
}

// 1.2.7: the v4.3 model's missing line names where to get it (it is a published download), and the
// switch, not the "Re-render" of 1.2.4.
TEST(GenFill, TheMissingV4LineSaysWhereToGetIt) {
    const QString why = app::genfill_v4_missing_text();
    EXPECT_TRUE(why.contains("Model packages")) << why.toStdString();
    EXPECT_FALSE(why.contains("v3")) << why.toStdString();   // 1.5 final (7 Dec 2026): v3 is retired, nothing to switch to
    EXPECT_FALSE(why.contains("not published")) << why.toStdString();
    EXPECT_FALSE(why.contains("Re-render off")) << why.toStdString();
}

// 7 Nov 2026: "More detail in the filled area", off by default (v3 as gated). 8 Nov 2026: --focus areas
// (a box per group of clipped areas; one area is the same box as --focus region).
TEST(GenFill, FocusOnTheFilledAreaIsOptIn) {
    app::GenFillSetup s{"/py", "/repo", "/models/wan", "/runs/lora.safetensors"};
    app::GenFillOptions o;
    EXPECT_FALSE(app::genfill_arguments(s, o, "m", "o").contains("--focus"));
    o.focus_region = true;
    const QStringList a = app::genfill_arguments(s, o, "m", "o");
    EXPECT_EQ(a[a.indexOf("--focus") + 1], "areas");
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_FALSE(w.deliver_choice().ai.focus_region);
    w.set_deliver("ai_focus", "1");
    EXPECT_TRUE(w.deliver_choice().ai.focus_region);
    EXPECT_TRUE(QSettings().value("deliver/aiFocus").toBool());
    ASSERT_NE(w.findChild<QWidget*>("deliverAiFocus"), nullptr);
    QSettings().clear();
}

// RUDRA 1.1 priority 5 (5 Nov 2026): the fill's fallback, on by default in Deliver, off in a bare options.
TEST(GenFill, TheFlickerFallbackIsOnInDeliver) {
    app::GenFillSetup s{"/py", "/repo", "/models/wan", "/runs/lora.safetensors"};
    app::GenFillOptions o;
    EXPECT_FALSE(app::genfill_arguments(s, o, "m", "o").contains("--fallback"));
    o.fallback = true;
    const QStringList a = app::genfill_arguments(s, o, "m", "o");
    EXPECT_EQ(a[a.indexOf("--fallback") + 1], "regions");   // 1.3.1
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_TRUE(w.deliver_choice().ai.fallback);
    w.set_deliver("ai_fallback", "0");
    EXPECT_FALSE(w.deliver_choice().ai.fallback);
    EXPECT_FALSE(QSettings().value("deliver/aiFallback").toBool());
    ASSERT_NE(w.findChild<QWidget*>("deliverAiFallback"), nullptr);
    QSettings().clear();
}

// RUDRA 1.1 priorities 3 and 4 (5 Nov 2026): the Deliver checks and the display signal in the pipe bar.
TEST(Deliver, MattesBracketsAndTheDisplaySignal) {
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_FALSE(w.deliver_choice().mattes);
    EXPECT_FALSE(w.deliver_choice().brackets);
    w.set_deliver("mattes", "1");
    w.set_deliver("brackets", "1");
    EXPECT_TRUE(w.deliver_choice().mattes);
    EXPECT_TRUE(w.deliver_choice().brackets);
    EXPECT_TRUE(QSettings().value("deliver/brackets").toBool());
    ASSERT_NE(w.findChild<QWidget*>("deliverMattes"), nullptr);
    ASSERT_NE(w.findChild<QWidget*>("deliverBrackets"), nullptr);
    auto* ds = w.findChild<QLabel*>("pipeDisplay");
    ASSERT_NE(ds, nullptr);
    EXPECT_TRUE(ds->text().startsWith("SDR") || ds->text().contains("reference white 203 nits")) << ds->text().toStdString();
    QSettings().clear();
}

// 1.5 (row 54): the list offers only the AI fill this RUDRA runs: v5, and v4.3 where RUDRA_GENFILL_V4=1 turns it on.
// The published list keeps v3 for older RUDRAs, and Check this computer's AI fill tick downloaded it beside v5.
TEST(AppModels, OnlyTheAiFillThisRudraRunsIsOffered) {
    std::vector<app::RemoteModel> all;
    for (const char* v : {"v3", "v4", "v5"}) {
        app::RemoteModel m;
        m.id = QStringLiteral("rudra_genfill_") + QLatin1String(v);
        m.folder = m.id;
        m.kind = QStringLiteral("genfill");
        all.push_back(m);
    }
    app::RemoteModel aces;
    aces.id = QStringLiteral("RUDRA_ACES_2");
    aces.kind = QStringLiteral("aces_v2");
    all.push_back(aces);
    auto ids = [](std::vector<app::RemoteModel> l) {
        app::drop_genfill_not_run_here(l);
        QStringList s;
        for (const auto& m : l) s << m.id;
        return s.join(',').toStdString();
    };
    const QByteArray had = qgetenv("RUDRA_GENFILL_V4");
    qunsetenv("RUDRA_GENFILL_V4");
    EXPECT_EQ(ids(all), "rudra_genfill_v5,RUDRA_ACES_2");
    qputenv("RUDRA_GENFILL_V4", "1");
    EXPECT_EQ(ids(all), "rudra_genfill_v4,rudra_genfill_v5,RUDRA_ACES_2");
    if (had.isNull()) qunsetenv("RUDRA_GENFILL_V4");
    else qputenv("RUDRA_GENFILL_V4", had);
}

// A downloaded AI fill LoRA is the one Deliver > AI fill uses (31 Oct 2026). 1.5 (row 54): the list a RUDRA is given
// offers no v3, a download is used only when it is v5 (or v4.3) by its SHA-256 (any downloaded LoRA was said to be
// used), and an old v3 download folder is said not to be used, in the log and in Check this computer.
TEST(AppModels, ADownloadedLoraIsUsedOnlyWhenItIsTheRegionFills) {
    QSettings().clear();
    QTemporaryDir tmp;
    QSettings().setValue("models/indexUrl", QUrl::fromLocalFile(tmp.path() + "/none.json").toString());
    QDir().mkpath(tmp.path() + "/src");
    const QByteArray lora(2048, 'l'), bright("{\"w\":1}");
    QJsonArray files;
    for (const auto& [name, data] : std::vector<std::pair<QString, QByteArray>>{{"rudra_genfill.safetensors", lora}, {"brightness.json", bright}}) {
        QFile f(tmp.path() + "/src/" + name);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write(data);
        f.close();
        files.append(QJsonObject{{"path", name}, {"url", QUrl::fromLocalFile(f.fileName()).toString()}, {"size", data.size()},
                                 {"sha256", QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex())}});
    }
    QJsonArray models;
    for (const char* v : {"v3", "v5"})
        models.append(QJsonObject{{"id", QStringLiteral("rudra_genfill_") + QLatin1String(v)},
                                  {"title", QStringLiteral("AI fill ") + QLatin1String(v)}, {"version", "1"}, {"kind", "genfill"},
                                  {"folder", QStringLiteral("rudra_genfill_") + QLatin1String(v)}, {"files", files}});
    app::MainWindow w(false);
    auto last_line = [&w] {
        const QStringList lines = w.log_panel()->plain_text().split('\n', Qt::SkipEmptyParts);
        return lines.isEmpty() ? QString() : lines.last();
    };
    auto* md = w.model_downloads();
    md->set_root(tmp.path() + "/models");
    md->set_models(*app::parse_model_index(QJsonDocument(QJsonObject{{"version", 1}, {"models", models}}).toJson()));
    EXPECT_EQ(md->model("rudra_genfill_v3"), nullptr);   // on the list for older RUDRAs, not offered here
    ASSERT_NE(md->model("rudra_genfill_v5"), nullptr);
    ASSERT_TRUE(md->download("rudra_genfill_v5"));
    ASSERT_TRUE(wait_for([&] { return md->active().isEmpty(); }));
    EXPECT_EQ(md->state("rudra_genfill_v5"), app::InstallState::Installed);
    // This stand-in is not v5 by its SHA-256: nothing is saved, and the log says why.
    EXPECT_TRUE(QSettings().value("genfill/loraV5").toString().isEmpty());
    EXPECT_TRUE(QSettings().value("genfill/lora").toString().isEmpty());
    EXPECT_TRUE(last_line().contains("is not RUDRA AI fill v5")) << last_line().toStdString();
    // An older RUDRA's v3 download is left alone, and neither the log nor Check this computer brings it up.
    ASSERT_TRUE(QDir().mkpath(tmp.path() + "/models/rudra_genfill_v3"));
    w.log("next");
    w.rescan_models();
    EXPECT_EQ(last_line(), "next");
    w.run("system-check");
    auto* d = find<app::SystemCheckDialog>(w, "systemCheck");
    ASSERT_NE(d, nullptr);
    app::MachineFacts f;
    f.windows = true;
    f.os = "Windows 11";
    f.windows_build = 26100;
    f.cpu_arch = "x86_64";
    f.gpus = std::vector<app::GpuFact>{{"NVIDIA GeForce RTX 4090", 24.0}};
    f.ram_gb = 32;
    f.free_gb = 120;
    d->set_facts(f);
    EXPECT_FALSE(d->report().contains("AI fill v3")) << d->report().toStdString();
    EXPECT_TRUE(QDir(tmp.path() + "/models/rudra_genfill_v3").exists());
    d->accept();
    QSettings().clear();
}

// 8 Nov 2026: the window fits the screen. A window narrower than the viewer's toolbar row
// keeps the right rail (Grade, Deliver) inside it: the viewer column takes what is left and
// its rows wrap, instead of pushing the rail past the window's (and the screen's) edge.
TEST(AppLayout, ANarrowWindowKeepsTheRightRailInside) {
    app::MainWindow w(false);
    w.resize(1280, 800);
    w.show();
    QApplication::processEvents();
    EXPECT_LE(w.width(), 1280);   // nothing forces the window wider than asked
    auto* rail = w.findChild<QWidget*>("railRight");
    ASSERT_NE(rail, nullptr);
    if (rail->isVisible()) {
        const QPoint edge = rail->mapTo(&w, QPoint(rail->width() - 1, 0));
        EXPECT_LT(edge.x(), w.width());
    }
}

// ---- view revision 6: the viewer toolbar (app/viewer_toolbar.cpp) ----
TEST(AppViewerToolbar, ControlsDriveTheSessionAndNeverTheGrade) {
    app::MainWindow w(false);
    w.show();
    const std::string params = w.session().params_json();
    auto* tool = w.findChild<QWidget*>("viewerToolbar");
    ASSERT_NE(tool, nullptr);
    // Inside the viewer's box, so the Pro boards' frame keeps its geometry.
    EXPECT_EQ(tool->parentWidget(), w.findChild<QWidget*>("viewer"));
    w.findChild<QPushButton*>("pillMore")->click();   // 1.5 final, second audit: the bar is the pill's ⋯
    struct ForgetAllControls { ~ForgetAllControls() { QSettings().remove(QStringLiteral("viewer/allControls")); } } forget_all_controls;
    auto* badge = w.findChild<QLabel*>("vtBadge");
    EXPECT_FALSE(badge->isVisibleTo(&w));
    w.findChild<QPushButton*>("vtBracket-2")->click();
    EXPECT_DOUBLE_EQ(w.session().view_ev, -2.0);
    EXPECT_TRUE(badge->isVisibleTo(&w));
    EXPECT_TRUE(badge->text().startsWith("VIEW"));
    EXPECT_EQ(w.findChild<QSlider*>("vtEvSlider")->value(), -20);
    w.findChild<QPushButton*>("vtStop")->click();   // 0 <-> the last value
    EXPECT_DOUBLE_EQ(w.session().view_ev, 0.0);
    w.findChild<QPushButton*>("vtStop")->click();
    EXPECT_DOUBLE_EQ(w.session().view_ev, -2.0);
    w.findChild<QPushButton*>("vtRange")->click();
    EXPECT_EQ(w.session().view_layer, 4);
    w.findChild<QPushButton*>("vtClip")->click();
    EXPECT_TRUE(w.session().clip_zebra);
    w.findChild<QPushButton*>("vtReset")->click();
    EXPECT_TRUE(w.session().viewer_neutral());
    EXPECT_FALSE(badge->isVisibleTo(&w));
    EXPECT_EQ(w.session().params_json(), params);   // the master's settings never moved
}

TEST(AppViewerToolbar, AltKeysReachTheViewer) {
    app::MainWindow w(false);
    w.show();
    w.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&w));
    QTest::keyClick(&w, Qt::Key_BracketLeft, Qt::AltModifier);
    EXPECT_DOUBLE_EQ(w.session().view_ev, -0.5);
    QTest::keyClick(&w, Qt::Key_B, Qt::AltModifier);   // the next bracket up: 0
    EXPECT_DOUBLE_EQ(w.session().view_ev, 0.0);
    QTest::keyClick(&w, Qt::Key_K, Qt::AltModifier);
    EXPECT_TRUE(w.session().clamp_zebra);
    QTest::keyClick(&w, Qt::Key_R, Qt::AltModifier);
    EXPECT_EQ(w.session().view_layer, 4);
}

// ---- view revision 7: the colour-managed viewer (app/colour_view.cpp, 17 Nov 2026) ----
#ifdef RUDRA_APP_VIEWER
TEST(AppColourView, TheViewerOffersTheOcioViewsTheWorkingSpacesAndTheChecks) {
    QSettings st;
    for (const char* k : {"viewer/ocioDisplay", "viewer/ocioView", "viewer/ocioSource", "viewer/working", "viewer/original"})
        st.remove(k);
    app::MainWindow w(true);
    w.show();
    auto* box = w.findChild<QComboBox*>("vtOcio");
    ASSERT_TRUE(box && w.viewer());
    // RUDRA's own view first, and by default: nothing changes until a view is picked.
    EXPECT_TRUE(box->itemData(0).toString().isEmpty());
    EXPECT_EQ(box->currentIndex(), 0);
    EXPECT_EQ(w.viewer()->view().ocio, nullptr);
    if (!ocio_viewer::available()) {
        EXPECT_FALSE(box->isEnabled());
        return;
    }
    // The views asked for are there (17 Nov 2026): SDR sRGB and Rec.709, HDR PQ 1000, P3-D65, Raw.
    for (const char* dv : {"sRGB - Display\tACES 2.0 - SDR 100 nits (Rec.709)",
                           "Rec.1886 Rec.709 - Display\tACES 2.0 - SDR 100 nits (Rec.709)",
                           "Rec.2100-PQ - Display\tACES 2.0 - HDR 1000 nits (P3 D65)",
                           "P3-D65 - Display\tACES 2.0 - SDR 100 nits (P3 D65)", "sRGB - Display\tRaw"})
        EXPECT_GT(box->findData(QString::fromUtf8(dv)), 0) << dv;
    const int pq = box->findData(QStringLiteral("Rec.2100-PQ - Display\tACES 2.0 - HDR 1000 nits (P3 D65)"));
    ASSERT_GT(pq, 0);
    box->setCurrentIndex(pq);
    emit box->activated(pq);
    EXPECT_EQ(w.colour_display(), "Rec.2100-PQ - Display");
    ViewParams v = w.viewer()->view();
    ASSERT_NE(v.ocio, nullptr);
    EXPECT_EQ(v.ocio->view, "ACES 2.0 - HDR 1000 nits (P3 D65)");
    EXPECT_TRUE(v.ocio->hdr);
    EXPECT_NE(v.original, nullptr);   // the original through an input transform
    // 1.3.0 (24 Nov 2026): read as an sRGB texture by default, as Nuke reads an SDR plate in an ACES 2.0 config.
    EXPECT_EQ(w.findChild<QComboBox*>("vtOriginal")->currentData().toString(), "space:sRGB Encoded Rec.709 (sRGB)");
    // ACES2065-1: the view is made again for it, and the probe reads it.
    auto* work = w.findChild<QComboBox*>("vtWorking");
    work->setCurrentIndex(1);
    emit work->activated(1);
    EXPECT_EQ(w.viewer()->view().working, WorkingSpace::Aces2065);
    EXPECT_EQ(w.viewer()->view().ocio->working, WorkingSpace::Aces2065);
    // The checks.
    w.findChild<QPushButton*>("vtGamut")->click();
    EXPECT_TRUE(w.viewer()->view().gamut_zebra);
    EXPECT_EQ(w.viewer()->view().gamut, Primaries::Ap1);
    w.findChild<QPushButton*>("vtInvalid")->click();
    EXPECT_TRUE(w.viewer()->view().invalid_zebra);
    // Back to RUDRA's view; the choice is kept for the next start.
    box->setCurrentIndex(0);
    emit box->activated(0);
    EXPECT_EQ(w.viewer()->view().ocio, nullptr);
    EXPECT_TRUE(QSettings().value("viewer/ocioDisplay").toString().isEmpty());
    EXPECT_EQ(QSettings().value("viewer/working").toInt(), 1);
    QSettings().remove("viewer/working");
    QSettings().remove("viewer/original");
}
#endif

// ---- the tau bands of the learned ACES route (core/aces_v2.hpp UserBand, 1 Nov 2026) ----
TEST(AcesBand, CommandArgumentsOnlyWhenOn) {
    app::AcesRunSettings s;
    s.package = "pkg";
    s.input = "in";
    s.out = "out";
    EXPECT_FALSE(app::aces_cli_arguments(s).contains("--tau-high"));   // off: the model as it is
    s.band_on = true;
    s.tau_high = 250;
    s.tau_low = -1;
    const QStringList a = app::aces_cli_arguments(s);
    EXPECT_EQ(a.at(a.indexOf("--tau-high") + 1), "250");
    EXPECT_EQ(a.at(a.indexOf("--tau-low") + 1), "-1");
}

TEST(AcesBand, DialogControlsPersistAndTellTheViewer) {
    QSettings().remove("aces/bandOn");
    QSettings().remove("aces/tauHigh");
    QSettings().remove("aces/tauLow");
    const auto root = aces_tmp("band_dialog");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    app::AcesMasterDialog d(nullptr, {root}, root / "frames");
    auto* band = d.findChild<QGroupBox*>("acesBand");
    auto* hi = d.findChild<QSpinBox*>("acesTauHigh");
    auto* lo = d.findChild<QSpinBox*>("acesTauLow");
    ASSERT_TRUE(band && hi && lo);
    EXPECT_FALSE(band->isChecked());   // off by default
    EXPECT_EQ(hi->value(), 254);       // the model's own bands when switched on
    EXPECT_EQ(lo->value(), 5);
    EXPECT_EQ(hi->minimum(), 128);
    EXPECT_EQ(hi->maximum(), 256);
    EXPECT_EQ(lo->minimum(), -1);
    EXPECT_EQ(lo->maximum(), 64);
    int told = 0;
    d.band_changed = [&] { ++told; };
    band->setChecked(true);
    hi->setValue(240);
    EXPECT_GE(told, 2);
    EXPECT_TRUE(QSettings().value("aces/bandOn").toBool());
    EXPECT_EQ(QSettings().value("aces/tauHigh").toInt(), 240);
    band->setChecked(false);
    EXPECT_FALSE(QSettings().value("aces/bandOn").toBool());
}

// ---- AI fill: which LoRA (4 Nov 2026, on the automatic setup) ----
TEST(GenFillIdentity, TheLoraIsIdentifiedByItsHash) {
    const auto dir = std::filesystem::temp_directory_path() / "rudra_genfill_identity";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto lora = dir / "rudra_genfill.safetensors";
    { std::ofstream(lora, std::ios::binary) << "not really a LoRA"; }
    const QString sha = app::genfill_file_sha256(lora);
    EXPECT_EQ(sha, QString::fromLatin1(QCryptographicHash::hash("not really a LoRA", QCryptographicHash::Sha256).toHex()));
    EXPECT_TRUE(app::genfill_lora_is_v3(lora, sha));
    EXPECT_FALSE(app::genfill_lora_is_v3(lora));   // not the published v3
    { std::ofstream(lora, std::ios::binary) << "another version, a different size"; }
    EXPECT_NE(app::genfill_file_sha256(lora), sha);   // the cache follows the file
    EXPECT_TRUE(app::genfill_file_sha256(dir / "missing.safetensors").isEmpty());
    std::filesystem::remove_all(dir);
}

// 1.5 final (7 Dec 2026): AI fill v3 is retired. A saved LoRA that is not a published region fill (v5, v4.3) is no
// longer used: the setup asks for v5 instead of running an unverified file.
TEST(GenFillIdentity, ASavedLoraThatIsNotTheRegionFillIsNotUsed) {
    const auto dir = std::filesystem::temp_directory_path() / "rudra_genfill_saved_v1";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "repo" / "rudra" / "genfill");
    std::filesystem::create_directories(dir / "wan" / "transformer");
    { std::ofstream(dir / "repo" / "rudra" / "genfill" / "run.py") << "#"; }
    { std::ofstream(dir / "wan" / "transformer" / "config.json") << "{}"; }
    { std::ofstream(dir / "v1.safetensors", std::ios::binary) << "an older LoRA"; }
    QSettings st;
    st.setValue("genfill/repo", app::from_path(dir / "repo"));
    st.setValue("genfill/python", "python");
    st.setValue("genfill/base", app::from_path(dir / "wan"));
    st.setValue("genfill/lora", app::from_path(dir / "v1.safetensors"));
    st.setValue("genfill/search", false);   // this machine's own models must not stand in
    st.setValue("models/downloadRoot", app::from_path(dir / "downloads"));
    QString why;
    const auto s = app::genfill_setup(&why);
    EXPECT_FALSE(s.has_value());
    EXPECT_TRUE(why.contains("RUDRA AI fill v5")) << why.toStdString();
    st.remove("genfill/search");
    st.remove("models/downloadRoot");
    for (const char* k : {"repo", "python", "base", "lora"}) st.remove(QStringLiteral("genfill/") + k);
    std::filesystem::remove_all(dir);
}

// 7 Dec 2026 (the review of 1.5, row 58): the Setup dialog's LoRA field did nothing once v3 was retired (the setup reads
// only genfill/loraV5 and genfill/loraV4). A file that is the region fill's LoRA by its SHA-256 is saved there; any other
// file is refused in words; an empty field finds it automatically again.
TEST(GenFillIdentity, TheSetupsLoraFieldSavesOnlyTheRegionFillsLora) {
    QSettings().clear();
    const auto root = fresh_dir("genfill-save-lora");
    std::filesystem::create_directories(root);
    write_text(root / "other.safetensors", "not a fill");
    const QString why = app::genfill_save_lora(QString::fromStdString((root / "other.safetensors").string()));
    EXPECT_TRUE(why.contains("not RUDRA AI fill v5")) << why.toStdString();
    EXPECT_TRUE(QSettings().value("genfill/loraV5").toString().isEmpty());
    EXPECT_FALSE(app::genfill_save_lora(QString::fromStdString((root / "missing.safetensors").string())).isEmpty());
    // A file that is v5 by its SHA-256 (the cache stands in for the hash of the real 300 MB file).
    const auto v5 = root / "v5.safetensors";
    write_text(v5, "v5");
    seed_as_v5(v5);
    QSettings().remove("genfill/loraV5");
    EXPECT_TRUE(app::genfill_save_lora(QString::fromStdString(v5.string())).isEmpty());
    EXPECT_EQ(QSettings().value("genfill/loraV5").toString(), QString::fromStdString(v5.string()));
    EXPECT_EQ(app::genfill_v5_lora(), v5);
    EXPECT_TRUE(app::genfill_save_lora(QStringLiteral("  ")).isEmpty());   // empty: found automatically again
    EXPECT_TRUE(QSettings().value("genfill/loraV5").toString().isEmpty());
    std::filesystem::remove_all(root);
    QSettings().clear();
}

// 7 Dec 2026 (the review of 1.5): the scripts, the Python and the base model are there and only RUDRA's own AI fill
// model is missing (every computer that had v3). The setup's reason is recognised as that, so Check this computer reads
// "Installed" for the base model and Python and the Setup dialog offers the download; they looked for "no LoRA", which
// the setup stopped saying when v3 was retired, and offered the 23 GB setup again.
TEST(GenFillIdentity, OnlyTheModelMissingIsRecognisedAsThat) {
    const auto dir = std::filesystem::temp_directory_path() / "rudra_genfill_only_model";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "repo" / "rudra" / "genfill");
    std::filesystem::create_directories(dir / "wan" / "transformer");
    { std::ofstream(dir / "repo" / "rudra" / "genfill" / "run.py") << "#"; }
    { std::ofstream(dir / "wan" / "transformer" / "config.json") << "{}"; }
    QSettings st;
    st.setValue("genfill/repo", app::from_path(dir / "repo"));
    st.setValue("genfill/python", "python");
    st.setValue("genfill/base", app::from_path(dir / "wan"));
    st.setValue("genfill/search", false);   // this machine's own models must not stand in
    st.setValue("models/downloadRoot", app::from_path(dir / "downloads"));
    st.remove("genfill/loraV5");
    st.remove("genfill/loraV4");
    QString why;
    EXPECT_FALSE(app::genfill_setup(&why).has_value());
    EXPECT_TRUE(app::genfill_only_model_missing(why)) << why.toStdString();
    EXPECT_TRUE(app::genfill_missing_text(why).contains("the AI fill model is not downloaded")) << why.toStdString();
    // Another part missing is not "only the model": the setup is offered then.
    st.setValue("genfill/python", app::from_path(dir / "no_python_here" / "python.exe"));
    EXPECT_FALSE(app::genfill_setup(&why).has_value());
    EXPECT_TRUE(why.contains("no Python")) << why.toStdString();
    EXPECT_FALSE(app::genfill_only_model_missing(why));
    EXPECT_FALSE(app::genfill_only_model_missing(QString()));
    st.remove("genfill/search");
    st.remove("models/downloadRoot");
    for (const char* k : {"repo", "python", "base", "lora"}) st.remove(QStringLiteral("genfill/") + k);
    std::filesystem::remove_all(dir);
}

// ---- shots off the list on the left (4 Nov 2026) ----
TEST(AppShots, ARecentShotComesOffTheListAndStaysOnDisk) {
    const auto dir = std::filesystem::temp_directory_path() / "rudra_shot_remove";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto a = dir / "a.png", b = dir / "b.png";
    { std::ofstream(a) << "x"; }
    { std::ofstream(b) << "x"; }
    QSettings().setValue("recent/sources", QStringList{app::from_path(a), app::from_path(b)});
    app::MainWindow w(false);
    w.forget_source(app::from_path(a));
    const QStringList left = QSettings().value("recent/sources").toStringList();
    EXPECT_FALSE(left.contains(QDir::cleanPath(app::from_path(a))));
    EXPECT_TRUE(left.contains(app::from_path(b)) || left.contains(QDir::cleanPath(app::from_path(b))));
    EXPECT_TRUE(std::filesystem::exists(a));   // only the list changes
    QSettings().remove("recent/sources");
    std::filesystem::remove_all(dir);
}

TEST(AppShots, EveryRecentRowHasARemoveButton) {
    const auto dir = std::filesystem::temp_directory_path() / "rudra_shot_rows";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    QStringList r;
    for (const char* n : {"one.png", "two.png", "three.png"}) {
        std::ofstream(dir / n) << "x";
        r << app::from_path(dir / n);
    }
    QSettings().setValue("recent/sources", r);
    app::MainWindow w(false);
    w.run("recent-clear");   // also proves Clear empties the rows, not only the menu
    QCoreApplication::processEvents();
    EXPECT_TRUE(w.findChildren<QToolButton*>("shotRemove").isEmpty());
    QSettings().setValue("recent/sources", r);
    w.forget_source(app::from_path(dir / "nothing-there.png"));   // refreshes the rows
    QCoreApplication::processEvents();
    EXPECT_EQ(w.findChildren<QToolButton*>("shotRemove").size(), 3);
    QSettings().remove("recent/sources");
    std::filesystem::remove_all(dir);
}

// ---- Clean shadows in the Learned ACES dialog (4 Nov 2026) ----
TEST(AcesCleanShadows, OffByDefaultSavedAndPassedOn) {
    QSettings().remove("aces/cleanShadows");
    app::AcesRunSettings s;
    s.package = "pkg";
    s.input = "in";
    s.out = "out";
    EXPECT_FALSE(app::aces_cli_arguments(s).contains("--clean-shadows"));
    s.clean_shadows = true;
    EXPECT_TRUE(app::aces_cli_arguments(s).contains("--clean-shadows"));
    const auto root = aces_tmp("clean_dialog");
    write_text(root / "pkg" / "manifest.json", aces_manifest(true, true).dump());
    app::AcesMasterDialog d(nullptr, {root}, root / "frames");
    auto* box = d.findChild<QCheckBox*>("acesCleanShadows");
    ASSERT_TRUE(box);
    EXPECT_FALSE(box->isChecked());   // off by default: plates exactly as the model made them
    int told = 0;
    d.band_changed = [&] { ++told; };
    box->setChecked(true);
    EXPECT_TRUE(QSettings().value("aces/cleanShadows").toBool());
    EXPECT_GE(told, 1);   // the viewer re-runs the frame
    QSettings().remove("aces/cleanShadows");
}

// ---- the right-hand columns never slide sideways (4 Nov 2026) ----
TEST(AppRail, TheDeliveryColumnCannotBePannedAndWrapsLongText) {
    app::MainWindow w(false);
    w.resize(1600, 900);
    w.show();
    QCoreApplication::processEvents();
    auto* scroll = w.findChild<QScrollArea*>("railscroll");
    ASSERT_TRUE(scroll);
    auto* col = scroll->widget();
    auto* longest = new QLabel(QString("Ready: Wan2.1-VACE-1.3B (D:/A.I/Devlopments/RADIANCE_STUDIO_Pack_dev/models/"
                                       "wan2.1-vace-1.3b-diffusers) + rudra_genfill.safetensors · AI fill v3, verified"), col);
    col->layout()->addWidget(longest);
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    EXPECT_TRUE(longest->wordWrap());                                  // made later, still wrapped
    EXPECT_LE(col->width(), scroll->viewport()->width());              // never wider than the column
    scroll->horizontalScrollBar()->setValue(80);                        // a swipe or Shift+wheel
    QCoreApplication::processEvents();
    EXPECT_EQ(scroll->horizontalScrollBar()->value(), 0);               // stays put
    auto* scopes = w.findChild<QScrollArea*>("scopesScroll");
    ASSERT_TRUE(scopes);
    scopes->horizontalScrollBar()->setValue(50);
    EXPECT_EQ(scopes->horizontalScrollBar()->value(), 0);
}

// ---- AI fill fixes the master in place (4 Nov 2026) ----
TEST(GenFillSwap, FilledFramesReplaceTheMasterAndTheOriginalsAreKept) {
    const auto root = std::filesystem::temp_directory_path() / "rudra_genfill_swap";
    std::filesystem::remove_all(root);
    const auto m = root / "master", f = root / "master_aifill";
    std::filesystem::create_directories(m);
    std::filesystem::create_directories(f / "review");
    for (const char* n : {"master.000001.exr", "master.000002.exr", "master.000003.exr"}) std::ofstream(m / n) << "original";
    for (const char* n : {"master.000001.exr", "master.000002.exr"}) std::ofstream(f / n) << "filled";
    std::ofstream(f / "extra.000009.exr") << "filled";   // no master frame of that name
    std::ofstream(f / "review" / "master.000001.a.png") << "review";
    std::filesystem::create_directories(root / "master_before_aifill");   // an earlier backup: never overwritten
    const auto r = app::genfill_replace_in_master(app::from_path(m), app::from_path(f));
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString();
    EXPECT_EQ(r.replaced, 2);
    EXPECT_EQ(r.skipped, 1);
    EXPECT_TRUE(r.backup.endsWith("master_before_aifill_2"));
    auto text = [](const std::filesystem::path& p) {
        std::ifstream in(p);
        std::string s;
        std::getline(in, s);
        return s;
    };
    EXPECT_EQ(text(m / "master.000001.exr"), "filled");     // fixed in place
    EXPECT_EQ(text(m / "master.000003.exr"), "original");   // not filled: untouched
    EXPECT_EQ(text(app::to_path(r.backup) / "master.000001.exr"), "original");   // kept
    EXPECT_TRUE(std::filesystem::exists(f / "review" / "master.000001.a.png"));  // the review stays
    EXPECT_TRUE(std::filesystem::exists(f / "extra.000009.exr"));
    std::filesystem::remove_all(root);
}

// ---- the viewer's AI fill (4 Nov 2026) ----
namespace rudra::app {
struct FillViewTestAccess {
    static void replace_shot(MainWindow& w, const QString& next) {
        const auto revision = w.shot_revision_;
        w.genfill_preview_.emplace();
        w.genfill_preview_->index = 0;
        w.genfill_preview_pinned_ = true;
        w.genfill_last_out_ = w.fill_view_out_ = QStringLiteral("saved-review");
        w.genfill_last_master_ = QStringLiteral("old-master");
        w.fill_view_files_ = QStringList{QStringLiteral("old-frame.exr")};
        w.cache_fill_frame(0, std::make_shared<NetworkLinearImage>(8, 8));
        w.open_source(next, true);
        EXPECT_NE(w.shot_revision_, revision);
        EXPECT_EQ(w.frame_count(), 1u);
        EXPECT_FALSE(w.genfill_preview_);
        EXPECT_FALSE(w.genfill_preview_pinned_);
        EXPECT_TRUE(w.fill_view_out_.isEmpty());
        EXPECT_TRUE(w.genfill_last_master_.isEmpty());
        EXPECT_TRUE(w.fill_view_files_.isEmpty());
        EXPECT_TRUE(w.fill_view_cache_.empty());
        EXPECT_FALSE(w.fill_view_frame(0));
        EXPECT_EQ(w.genfill_last_out(), QStringLiteral("saved-review"));
    }
    static void scrub(MainWindow& w) {
        auto small = std::make_shared<NetworkLinearImage>(8, 8);
        for (int i = 0; i < 50; ++i) w.cache_fill_frame(i, small);
        EXPECT_EQ(w.fill_view_cache_.size(), 16u);
        EXPECT_EQ(w.fill_view_cache_.begin()->first, 34);
        for (int i = 49; i >= 0; --i) w.cache_fill_frame(i, small);
        EXPECT_EQ(w.fill_view_cache_.rbegin()->first, 15);
        w.fill_view_cache_.clear();
        auto hd = std::make_shared<NetworkLinearImage>(1080, 1920);
        for (int i = 0; i < 10; ++i) w.cache_fill_frame(i, hd);
        EXPECT_EQ(w.fill_view_cache_.size(), 5u);
        EXPECT_EQ(w.fill_view_cache_.begin()->first, 5);
    }
};
}  // namespace rudra::app

TEST(AppFillView, AnotherShotOrReloadCannotReuseTheLastFill) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "PNG source requires still decode";
#else
    QSettings().clear();
    app::MainWindow w(false);
    const auto root = fresh_dir("fill-shot-change");
    for (const char* name : {"first", "next"}) {
        std::filesystem::create_directories(root / name);
        std::filesystem::copy_file(decode_dir() / "png8_rgb.png", root / name / "frame.png");
    }
    w.open_source(QString::fromStdString((root / "first").string()), true);
    ASSERT_EQ(w.frame_count(), 1u);
    const auto next = QString::fromStdString((root / "next").string());
    app::FillViewTestAccess::replace_shot(w, next);
    app::FillViewTestAccess::replace_shot(w, next);
#endif
}

TEST(AppFillView, CacheBoundsBothSmallAndFullSizeFrames) {
    QSettings().clear();
    app::MainWindow w(false);
    app::FillViewTestAccess::scrub(w);
}

TEST(AppFillView, TheViewerHasAnAiFillToggleThatIsSafeWithoutAFill) {
    QSettings().clear();
    app::MainWindow w(false);
    auto* b = w.findChild<QPushButton*>("vtAiFill");
    if (!b) GTEST_SKIP() << "the viewer bar is built with the viewer only";
    EXPECT_TRUE(b->isCheckable());
    // 24 Nov 2026 (Ahmed, the approved mockup): the button IS the AI fill, on or off, the same switch as Reconstruct
    // > AI generation; grey "AI fill" off, blue "AI fill on" on. A computer that cannot run it (the tests' main):
    // off at launch, and the tooltip says why.
    EXPECT_FALSE(w.ai_generation());
    EXPECT_FALSE(b->isChecked());
    EXPECT_EQ(b->text(), "AI fill");
    EXPECT_TRUE(b->toolTip().startsWith("AI fill is off. Click to turn it on")) << b->toolTip().toStdString();
    EXPECT_TRUE(b->toolTip().contains("cannot run")) << b->toolTip().toStdString();
    // Nothing filled yet: a click turns it on (and Reconstruct's switch with it); the viewer has nothing to show.
    b->setChecked(true);
    EXPECT_TRUE(b->isChecked());
    EXPECT_TRUE(w.ai_generation());
    EXPECT_FALSE(w.fill_view_on());
    EXPECT_EQ(b->text(), "AI fill on");
    EXPECT_TRUE(dynamic_cast<app::CheckRow*>(w.findChild<QWidget*>("reconAiGeneration"))->on());
    // Reconstruct's switch is the same switch, both ways.
    w.set_deliver("ai_generation", "0");
    EXPECT_FALSE(b->isChecked());
    EXPECT_EQ(b->text(), "AI fill");
    w.set_deliver("ai_generation", "1");
    EXPECT_TRUE(b->isChecked());
    EXPECT_EQ(b->text(), "AI fill on");
    // A fill on screen (a preview or a finished fill; here the view itself) leaves the button as it is; a click
    // off takes the fill off the viewer too.
    w.set_fill_view(true);
    EXPECT_TRUE(b->isChecked());
    b->setChecked(false);
    EXPECT_FALSE(w.ai_generation());
    EXPECT_FALSE(w.fill_view_on());
    EXPECT_EQ(b->text(), "AI fill");
    // 1.3 (24 Nov 2026, Ahmed): the fill is on the RUDRA side only and the SDR side shows the source, so showing it
    // leaves the start's SDR | RUDRA wipe where it is (21 Nov it took the wipe off), in both states.
    w.open_compare_view();
    w.session().set_wipe(0.3);
    ASSERT_TRUE(w.session().wipe.has_value());
    w.set_fill_view(true);
    ASSERT_TRUE(w.session().wipe.has_value());
    EXPECT_DOUBLE_EQ(*w.session().wipe, 0.3);
    EXPECT_EQ(w.session().wipe_left, "sdr_203");
    EXPECT_EQ(w.session().wipe_right, "model");
    w.set_fill_view(false);
    ASSERT_TRUE(w.session().wipe.has_value());
    EXPECT_DOUBLE_EQ(*w.session().wipe, 0.3);
    // A wipe with no RUDRA side (SDR | Original): the fill takes the right side.
    w.session().set_wipe_sources("sdr", "baseline");
    w.set_fill_view(true);
    EXPECT_EQ(w.session().wipe_left, "sdr");
    EXPECT_EQ(w.session().wipe_right, "model");
    w.set_fill_view(false);
    // No wipe, Baseline shown: RUDRA is shown, where the fill is.
    w.session().toggle_wipe();
    ASSERT_FALSE(w.session().wipe.has_value());
    w.session().set_show("baseline");
    w.set_fill_view(true);
    EXPECT_EQ(w.session().show, "model");
    EXPECT_FALSE(w.session().wipe.has_value());
    w.set_fill_view(false);
}

// ---- 1.3 (23 Nov 2026): "What AI drew" sits beside the AI fill button, shown while there is a preview ----
TEST(AppFillView, WhatAiDrewSitsBesideTheAiFillButton) {
    app::MainWindow w(false);
    auto* fill = w.findChild<QPushButton*>("vtAiFill");
    auto* drew = w.findChild<QPushButton*>("vtAiInvented");
    if (!fill) GTEST_SKIP() << "the viewer bar is built with the viewer only";
    ASSERT_NE(drew, nullptr);
    EXPECT_TRUE(drew->isCheckable());
    EXPECT_EQ(drew->parentWidget(), fill->parentWidget());   // on the viewer's bar, with the fill
    w.sync_ai_generation();
    EXPECT_TRUE(drew->isHidden());                             // no preview, nothing to show
    drew->click();                                             // safe without a preview
}

// ---- 1.3 (23 Nov 2026): on an SDR screen the AI fill is shown through a tone-mapped view ----
// RUDRA's own view does no tone mapping: a fill above SDR white was plain white (09V's door, 21 Nov).
TEST(AppFillView, TheFillIsShownThroughAToneMappedViewAndTheViewComesBack) {
    QSettings().clear();
    app::MainWindow w(false);
    w.set_colour_view(QString(), QString());
    w.session().set_view_ev(0.0);
    w.set_fill_view(true);
    EXPECT_DOUBLE_EQ(w.session().view_ev, -2.0);
    const bool ocio = !w.colour_display().isEmpty();   // the built-in config needs OpenColorIO
    if (ocio) EXPECT_TRUE(w.colour_view().startsWith("ACES 2.0 - SDR 100 nits")) << w.colour_view().toStdString();
    w.set_fill_view(false);
    EXPECT_TRUE(w.colour_display().isEmpty());
    EXPECT_DOUBLE_EQ(w.session().view_ev, 0.0);
    // What the user changes while it is on stays theirs.
    w.set_fill_view(true);
    w.session().set_view_ev(-1.0);
    w.set_fill_view(false);
    EXPECT_DOUBLE_EQ(w.session().view_ev, -1.0);
    // An exposure the user set before is not touched; nor is an OCIO view they picked.
    w.set_fill_view(true);
    EXPECT_DOUBLE_EQ(w.session().view_ev, -1.0);
    w.set_fill_view(false);
    // Off in the settings: nothing changes.
    QSettings().setValue("viewer/fillToneMapped", false);
    w.session().set_view_ev(0.0);
    w.set_fill_view(true);
    EXPECT_DOUBLE_EQ(w.session().view_ev, 0.0);
    EXPECT_TRUE(w.colour_display().isEmpty());
    w.set_fill_view(false);
    QSettings().clear();
}

// ---- why a finished preview may look like nothing (6 Nov 2026) ----
TEST(AppFillView, ThePreviewSaysWhyItShowsNothing) {
    EXPECT_TRUE(app::genfill_preview_hint(0.0, false, 1000).contains("Nothing was invented"));
    EXPECT_TRUE(app::genfill_preview_hint(0.0, true, 1000).contains("inside the reconstruction region"));
    EXPECT_TRUE(app::genfill_preview_hint(0.02, false, 203).contains("203-nit"));
    EXPECT_TRUE(app::genfill_preview_hint(0.02, false, 1000).isEmpty());
}

// ---- 1.2.6 (18 Nov 2026, user feedback on 09V.mp4): where the AI fill acts on this frame ----
TEST(AppFillView, TheFrameLineSaysWhyANearWhiteAreaIsNotFilled) {
    AiFillRegion none;
    EXPECT_TRUE(app::ai_fill_frame_text(none, 250).contains("no clipped highlights"));
    AiFillRegion door;
    door.seen_pct = 8.1;
    door.specks_pct = 0.4;
    EXPECT_TRUE(app::ai_fill_frame_text(door, 250).contains("nothing to fill"));
    EXPECT_TRUE(app::ai_fill_frame_text(door, 250).contains("250\u2013254"));
    const QString tip = app::ai_fill_frame_tip(door, 250);   // the region fill's, the one AI fill since v3 was retired
    EXPECT_TRUE(tip.contains("code 250 and above")) << tip.toStdString();
    EXPECT_TRUE(tip.contains("Tinted areas keep the original picture")) << tip.toStdString();
    EXPECT_FALSE(tip.contains("v3")) << tip.toStdString();
    AiFillRegion sky;
    sky.seen_pct = 9.0;
    sky.filled_pct = 0.26;
    EXPECT_EQ(app::ai_fill_frame_text(sky, 250), QStringLiteral("This frame: fills 0.26 % \u00b7 the model sees 9.0 %"));
}

// ---- 1.2.6 (user request): a progress bar while the AI fill runs ----
TEST(AppFillView, TheAiFillHasAProgressBar) {
    EXPECT_DOUBLE_EQ(app::genfill_progress_share(0.0, 1.0, 1, 1, 15, 30), 0.5);
    EXPECT_DOUBLE_EQ(app::genfill_progress_share(0.0, 1.0, 2, 4, 0, 30), 0.25);
    EXPECT_DOUBLE_EQ(app::genfill_progress_share(0.1, 0.9, 4, 4, 30, 30), 0.9);
    EXPECT_DOUBLE_EQ(app::genfill_progress_share(0.0, 1.0, 9, 4, 99, 30), 1.0);   // clamped
    QSettings().clear();
    app::MainWindow w(false);
    auto* card = w.findChild<QProgressBar*>("deliverAiProgress");
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(w.findChild<QProgressBar*>("viewerAiProgress"), nullptr);   // 21 Nov 2026: on the AI generation card only
    EXPECT_TRUE(card->isHidden());
    w.set_ai_progress(-1.0, "loading the fill model (once)");
    EXPECT_FALSE(card->isHidden());
    EXPECT_EQ(card->maximum(), 0);   // busy
    w.set_ai_progress(0.42, "step 12 / 30");
    EXPECT_EQ(card->maximum(), 1000);
    EXPECT_EQ(card->value(), 420);
    EXPECT_TRUE(card->text().contains("42")) << card->text().toStdString();
    EXPECT_TRUE(card->text().contains("step 12 / 30"));
    w.ai_progress_done();
    EXPECT_TRUE(card->isHidden());
}

#ifdef RUDRA_HAVE_STILL_DECODE   // it opens PNG frames: CI's Qt shell build has no still decode (it waited forever)
TEST(AppFillView, TheAiFillCardShowsWhereItFillsOnTheFrameOnScreen) {
    QSettings().clear();
    app::MainWindow w(false);
    w.set_deliver("source", "analytic");
    w.session().set_container("aces");
    w.set_deliver("image", "exr32");
    w.set_deliver("ai_generation", "1");   // 21 Nov 2026: the frame line is Reconstruct's AI generation card's
    const auto shot = fresh_dir("ai-fill-region");
    std::filesystem::create_directories(shot);
    QImage door(64, 48, QImage::Format_RGB32);
    door.fill(QColor(40, 50, 60));
    for (int y = 8; y < 40; ++y)
        for (int x = 16; x < 48; ++x) door.setPixel(x, y, qRgb(252, 252, 252));   // near white: seen, not filled
    ASSERT_TRUE(door.save(QString::fromStdString((shot / "a.png").string())));
    QImage blown = door;
    for (int y = 12; y < 30; ++y)
        for (int x = 20; x < 40; ++x) blown.setPixel(x, y, qRgb(255, 255, 255));
    ASSERT_TRUE(blown.save(QString::fromStdString((shot / "b.png").string())));
    w.open_source(QString::fromStdString(shot.string()), true);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    auto* info = w.findChild<QLabel*>("deliverAiFrameInfo");
    ASSERT_NE(info, nullptr);
    // 1.5 final (7 Dec 2026): AI fill v3 is retired. v3 filled only code 255, so this near-white door was "nothing to
    // fill"; the region fill (v5) redraws its whole region, codes 240 and up, the near-white door included.
    ASSERT_TRUE(wait_for([&] { return info->text().contains(app::genfill_region_name() + " redraws 33.3 %"); }))
        << info->text().toStdString();
    EXPECT_TRUE(info->text().contains("(codes 240 and up)")) << info->text().toStdString();
    EXPECT_FALSE(info->isHidden());
    EXPECT_EQ(info->property("state").toString(), "");
    const auto r = w.ai_fill_region_now();
    ASSERT_TRUE(r.has_value());
    EXPECT_NEAR(r->filled_pct, 100.0 * 32 * 32 / (64 * 48), 0.01);
    // The blown frame: the same region, the clipped core inside the door included.
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 1; }));
    ASSERT_TRUE(wait_for([&] { return info->text().contains(" redraws 33.3 %"); })) << info->text().toStdString();
    EXPECT_NEAR(w.ai_fill_region_now()->filled_pct, 100.0 * 32 * 32 / (64 * 48), 0.01);
    // v3's switch is gone: asking for v3 still runs the region fill.
    w.set_deliver("ai_rerender", "0");
    EXPECT_TRUE(info->text().contains(" redraws 33.3 %")) << info->text().toStdString();
    // "Where it fills" on and off; the AI fill's own view turns it off.
    auto* where = w.findChild<QPushButton*>("deliverAiShowRegion");
    ASSERT_NE(where, nullptr);
    EXPECT_FALSE(where->isHidden());
    where->click();
    EXPECT_TRUE(w.ai_region_view());
    w.set_fill_view(true);
    EXPECT_FALSE(w.ai_region_view());
    EXPECT_FALSE(where->isChecked());
    w.set_fill_view(false);
    where->click();
    EXPECT_TRUE(w.ai_region_view());
    where->click();
    EXPECT_FALSE(w.ai_region_view());
    w.set_deliver("ai_generation", "0");
    EXPECT_TRUE(info->isHidden());
    EXPECT_TRUE(where->isHidden());
}
#endif

// ---- AI fill from a package (7 Nov 2026): the bootstrap beside the packaged python/, or in the
// repository's scripts/; the fill's own Python under the app's data folder ----
TEST(GenFill, TheBootstrapIsFoundInAPackageOrTheRepository) {
#ifdef _WIN32
    const char* name = "genfill_bootstrap.ps1";
#else
    const char* name = "genfill_bootstrap.sh";
#endif
    const auto root = std::filesystem::temp_directory_path() / "rudra_genfill_bootstrap";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "package" / "python");
    std::filesystem::create_directories(root / "repo" / "scripts");
    std::ofstream(root / "package" / "python" / name) << "#";
    std::ofstream(root / "repo" / "scripts" / name) << "#";
    EXPECT_EQ(app::genfill_bootstrap_script(root / "package" / "python"), root / "package" / "python" / name);
    EXPECT_EQ(app::genfill_bootstrap_script(root / "repo"), root / "repo" / "scripts" / name);
    EXPECT_TRUE(app::genfill_bootstrap_script(root / "nowhere").empty());
    EXPECT_TRUE(app::genfill_bootstrap_script({}).empty());
    EXPECT_EQ(app::genfill_bootstrap_root().filename(), "genfill");
    const auto py = app::genfill_bootstrap_python();
    EXPECT_EQ(py.parent_path().parent_path().parent_path(), app::genfill_bootstrap_root());   // <root>/venv/<bin>/python
    std::filesystem::remove_all(root);
}

// ---- the region histogram says how much acts, as the tint (7 Nov 2026) ----
TEST(AppRegion, TheHistogramCaptionSaysHowMuchActs) {
    app::RegionHistogramView v;
    RegionHistogram h;
    h.counts = {0.5, 0.5};
    h.weight = {0.0f, 1.0f};
    h.reached = 0.25;
    h.strong = 0.1;
    v.set(h, {0.2f, 0.85f, 0.95f}, true);
    EXPECT_TRUE(v.caption().contains("Acts on 25.0 %")) << v.caption().toStdString();
    EXPECT_TRUE(v.caption().contains("10.0 %"));
    EXPECT_TRUE(v.caption().contains("built-in priors"));
    v.set(h, {0.2f, 0.85f, 0.95f}, false);
    EXPECT_FALSE(v.caption().contains("built-in priors"));
}

// ---- 21 Nov 2026 (user feedback): the AI fill in three places, one job each. The viewer: one
// button, the fill on or off. Reconstruct: AI generation, its switch, the area, Preview and every
// setting. Deliver: one checkbox, whether the export includes the fill. ----
TEST(AppFillView, TheAiFillIsSplitIntoViewerReconstructAndDeliver) {
    QSettings().clear();
    {
        app::MainWindow w(false);
        EXPECT_EQ(w.findChild<QWidget*>("viewerAiPromptBar"), nullptr);   // no prompt bar over the viewer
        EXPECT_EQ(w.findChildren<QWidget*>("aiSuggestChips").size(), 1);   // the suggestions: on the card only
        QWidget* rec = w.findChild<QWidget*>("reconAiCard");
        QWidget* del = w.findChild<QWidget*>("deliverAiCard");
        ASSERT_NE(rec, nullptr);
        ASSERT_NE(del, nullptr);
        for (const char* id : {"reconAiGeneration", "deliverAiFillOptions", "deliverAiKeepDetail",
                               "deliverAiShowRegion", "deliverAiPromptHighlight", "deliverAiSuggest", "deliverAiPreview",
                               "deliverAiShowMask", "deliverAiProgress", "deliverAiSetupButton", "deliverAiReview",
                               "deliverAiAdvancedBox", "deliverAiTauHigh"}) {
            QWidget* x = w.findChild<QWidget*>(id);
            ASSERT_NE(x, nullptr) << id;
            EXPECT_TRUE(rec->isAncestorOf(x)) << id;
        }
        // Deliver: the one checkbox and nothing else.
        QWidget* fill = w.findChild<QWidget*>("deliverAiFill");
        ASSERT_NE(fill, nullptr);
        EXPECT_EQ(del->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly), QList<QWidget*>{fill});
        EXPECT_EQ(dynamic_cast<app::CheckRow*>(fill)->label()->text(), QStringLiteral("AI Fill Generation (Experimental)"));
        // Fill or master is the viewer's button: the card has no Fill / Master views of its own.
        EXPECT_EQ(w.findChild<QWidget*>("deliverAiShowFill"), nullptr);
        EXPECT_EQ(w.findChild<QWidget*>("deliverAiShowMaster"), nullptr);
        // Off by default; Deliver's checkbox waits for it and counts only while it is on.
        EXPECT_FALSE(w.ai_generation());
        EXPECT_TRUE(w.findChild<QWidget*>("deliverAiFillOptions")->isHidden());
        EXPECT_FALSE(fill->isEnabled());
        // Greyed out, it says why (Deliver's other switch lines are tooltips).
        EXPECT_FALSE(dynamic_cast<app::CheckRow*>(fill)->hint()->isHidden());
        EXPECT_TRUE(dynamic_cast<app::CheckRow*>(fill)->hint()->text().contains("Reconstruct"));
        w.set_deliver("ai_fill", "1");
        EXPECT_FALSE(w.deliver_for_batch().ai_fill);
        w.set_deliver("ai_generation", "1");
        EXPECT_FALSE(QSettings().contains("reconstruct/aiGeneration"));   // 24 Nov 2026: for this session only
        EXPECT_TRUE(fill->isEnabled());
        EXPECT_TRUE(dynamic_cast<app::CheckRow*>(fill)->hint()->isHidden());
        EXPECT_FALSE(w.findChild<QWidget*>("deliverAiFillOptions")->isHidden());
        EXPECT_TRUE(dynamic_cast<app::CheckRow*>(w.findChild<QWidget*>("reconAiGeneration"))->on());
        EXPECT_TRUE(w.deliver_for_batch().ai_fill);
        w.set_deliver("ai_generation", "0");
        EXPECT_FALSE(w.deliver_for_batch().ai_fill);
        EXPECT_FALSE(fill->isEnabled());
        w.set_deliver("ai_generation", "1");
        EXPECT_TRUE(w.deliver_for_batch().ai_fill);   // Deliver's own choice was kept
    }
    // 24 Nov 2026 (Ahmed): on a computer that cannot run the fill (the tests' main) it is off at launch, whatever an
    // older RUDRA saved; TheAiFillStartsOnWhereThisComputerCanRunIt has the computer that can.
    QSettings().clear();
    QSettings().setValue("deliver/aiFill", true);
    QSettings().setValue("reconstruct/aiGeneration", true);
    app::MainWindow old(false);
    EXPECT_FALSE(old.ai_generation());
    EXPECT_FALSE(old.deliver_for_batch().ai_fill);
    QSettings().clear();
}

// ---- 24 Nov 2026 (Ahmed): the AI fill starts on where this computer can run it (a 16 GB NVIDIA GPU, or Apple
// silicon with 16 GB, and the AI fill installed) and off anywhere else. Deliver's checkbox stays off at launch:
// a render adds the fill only when it is ticked. ----
TEST(AppFillView, TheAiFillStartsOnWhereThisComputerCanRunIt) {
    QSettings().clear();
    QSettings().setValue("deliver/aiFill", true);               // what an older RUDRA saved: not read
    QSettings().setValue("reconstruct/aiGeneration", false);    // nor this
    app::set_aifill_here_for_tests(true);
    {
        app::MainWindow w(false);
        EXPECT_TRUE(w.ai_generation());
        EXPECT_FALSE(w.deliver_for_batch().ai_fill);
        EXPECT_FALSE(w.findChild<QWidget*>("deliverAiFillOptions")->isHidden());
        EXPECT_TRUE(dynamic_cast<app::CheckRow*>(w.findChild<QWidget*>("reconAiGeneration"))->on());
        if (auto* b = w.findChild<QPushButton*>("vtAiFill")) {
            EXPECT_TRUE(b->isChecked());
            EXPECT_EQ(b->text(), "AI fill on");
            b->setChecked(false);   // one click: off, for this session
            EXPECT_FALSE(w.ai_generation());
            EXPECT_EQ(b->text(), "AI fill");
            EXPECT_EQ(b->toolTip(), "AI fill is off. Click to turn it on");   // nothing stops it here
        }
    }
    {
        app::MainWindow again(false);   // the next launch decides again
        EXPECT_TRUE(again.ai_generation());
    }
    app::set_aifill_here_for_tests(false);
    {
        app::MainWindow w(false);
        EXPECT_FALSE(w.ai_generation());
        EXPECT_FALSE(w.deliver_for_batch().ai_fill);
        if (auto* b = w.findChild<QPushButton*>("vtAiFill")) {
            EXPECT_FALSE(b->isChecked());
            EXPECT_EQ(b->text(), "AI fill");
        }
    }
    QSettings().clear();
}

// ---- the viewer's AI fill finds the fill after it moved into the master (5 Nov 2026) ----
TEST(GenFillSwap, TheViewerFindsTheFillBeforeAndAfterItMovesIntoTheMaster) {
    const auto root = std::filesystem::temp_directory_path() / "rudra_genfill_view";
    std::filesystem::remove_all(root);
    const auto m = root / "master", f = root / "master_aifill";
    std::filesystem::create_directories(m);
    std::filesystem::create_directories(f);
    for (const char* n : {"master.000001.exr", "master.000002.exr"}) {
        std::ofstream(m / n) << "original";
        std::ofstream(f / n) << "filled";
    }
    // Before the move: the fill folder's frames.
    auto before = app::genfill_filled_frames(app::from_path(f), app::from_path(m));
    ASSERT_EQ(before.size(), 2);
    EXPECT_TRUE(before[0].contains("master_aifill"));
    // A master never filled: nothing, even though it has frames.
    EXPECT_TRUE(app::genfill_filled_frames(QString(), app::from_path(m)).isEmpty());
    // After the in-place move: the master's frames (they are the fill now).
    ASSERT_TRUE(app::genfill_replace_in_master(app::from_path(m), app::from_path(f)).error.isEmpty());
    auto after = app::genfill_filled_frames(app::from_path(f), app::from_path(m));
    ASSERT_EQ(after.size(), 2);
    EXPECT_FALSE(after[0].contains("master_aifill"));
    {
        std::ifstream in(app::to_path(after[0]));   // closed before the folder goes: Windows will not delete an open file
        std::string s;
        std::getline(in, s);
        EXPECT_EQ(s, "filled");
    }
    std::filesystem::remove_all(root);
}

// ---- 1.5: an AI-filled movie without "Keep the EXR masters" keeps only the movie (and the reports) ----
TEST(GenFillSwap, AFilledMovieWithoutKeepExrDropsItsWorkingFramesOnly) {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / "rudra_genfill_drop";
    fs::remove_all(root);
    const auto m = root / "SH010", f = root / "SH010_aifill";
    fs::create_directories(m / "mask");
    fs::create_directories(f / "mask");
    for (const char* n : {"SH010.1001.exr", "SH010.1002.exr"}) {
        std::ofstream(m / n) << "master";
        std::ofstream(m / "mask" / n) << "mask";
        std::ofstream(f / n) << "filled";
        std::ofstream(f / "mask" / n) << "mask";
    }
    std::ofstream(m / "SH010.mov") << "movie";
    std::ofstream(m / "provenance.json") << "{}";
    std::ofstream(m / "OTHER.1001.exr") << "another render";   // not this render's: stays
    std::ofstream(f / "genfill.json") << "{}";
    const QStringList filled{app::from_path(f / "SH010.1001.exr"), app::from_path(f / "SH010.1002.exr")};
    EXPECT_EQ(app::genfill_drop_working_exr(app::from_path(m), app::from_path(f), filled), 8);
    EXPECT_TRUE(fs::exists(m / "SH010.mov"));
    EXPECT_TRUE(fs::exists(m / "provenance.json"));
    EXPECT_TRUE(fs::exists(m / "OTHER.1001.exr"));
    EXPECT_TRUE(fs::exists(f / "genfill.json"));
    EXPECT_FALSE(fs::exists(m / "SH010.1001.exr"));
    EXPECT_FALSE(fs::exists(m / "mask"));
    EXPECT_FALSE(fs::exists(f / "SH010.1002.exr"));
    // After an in-place fix the originals are in <master>_before_aifill: those go too, and the empty folder.
    fs::remove_all(root);
    fs::create_directories(m);
    fs::create_directories(root / "SH010_before_aifill");
    std::ofstream(m / "SH010.1001.exr") << "filled";
    std::ofstream(root / "SH010_before_aifill" / "SH010.1001.exr") << "original";
    EXPECT_EQ(app::genfill_drop_working_exr(app::from_path(m), QString(), {app::from_path(m / "SH010.1001.exr")}), 2);
    EXPECT_FALSE(fs::exists(root / "SH010_before_aifill"));
    EXPECT_EQ(app::genfill_drop_working_exr(app::from_path(m), QString(), {}), 0);
    fs::remove_all(root);
}

// ---- review, 9 Nov 2026: the update feed read by type; HTTP errors and whole .part files in the downloader ----
#include <QTcpServer>
#include <QTcpSocket>

TEST(AppUpdates, AFeedWithFieldsOfAnotherTypeIsSkippedNotThrown) {
    // json::value() throws on "draft": null; under the reply's slot nothing caught it.
    const std::string feed = R"([
        {"tag_name": "v9.0.0", "html_url": "u9", "draft": null, "prerelease": null},
        {"tag_name": null, "html_url": "un"},
        {"tag_name": 7},
        {"tag_name": "v1.4.0", "html_url": null, "prerelease": false},
        {"tag_name": "v1.3.0", "html_url": "u13", "prerelease": "no"},
        "not an object", 3, null])";
    std::optional<app::ReleaseInfo> r;
    ASSERT_NO_THROW(r = app::newest_release(feed, false));
    ASSERT_TRUE(r);
    EXPECT_EQ(r->version, "9.0.0");   // null flags read as not set
    EXPECT_EQ(r->url, "u9");
    ASSERT_NO_THROW(r = app::newest_release(R"([{"tag_name": "v1.4.0", "html_url": 5}])", false));
    ASSERT_TRUE(r);
    EXPECT_EQ(r->url, "");
}

namespace {

// One reply per connection, then closed: what the downloader's requests meet.
struct TinyHttp {
    QTcpServer server;
    int status = 200;
    QByteArray body;
    int requests = 0;
    QByteArray last_request;
    TinyHttp() {
        server.listen(QHostAddress::LocalHost);
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            while (QTcpSocket* s = server.nextPendingConnection()) {
                QObject::connect(s, &QTcpSocket::readyRead, s, [this, s] {
                    last_request += s->readAll();
                    if (!last_request.contains("\r\n\r\n")) return;
                    ++requests;
                    s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Length: " + QByteArray::number(body.size()) +
                             "\r\nConnection: close\r\n\r\n" + body);
                    s->disconnectFromHost();
                });
                QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
    }
    QString url(const QString& path) const { return QStringLiteral("http://127.0.0.1:%1/%2").arg(server.serverPort()).arg(path); }
};

app::RemoteModel one_file_model(const QString& url, const QByteArray& content) {
    app::RemoteModel m;
    m.id = "demo";
    m.title = "Demo model";
    m.version = "1.0";
    m.folder = "demo_pkg";
    app::RemoteFile f;
    f.path = "weights.bin";
    f.url = url;
    f.size = content.size();
    f.sha256 = sha256_of(content);
    m.files.push_back(f);
    return m;
}

}  // namespace

TEST(AppModels, AnHttpErrorIsSaidAndItsPageNeverReachesThePart) {
    QSettings().clear();
    QTemporaryDir tmp;
    const QByteArray weights(50000, 'w');
    TinyHttp http;
    ASSERT_TRUE(http.server.isListening());
    http.status = 404;
    http.body = QByteArray(700, 'E');   // the error page
    QNetworkAccessManager net;
    QObject owner;
    app::ModelDownloads md(&net, &owner);
    md.set_root(tmp.path() + "/models");
    md.set_models({one_file_model(http.url("weights.bin"), weights)});
    ASSERT_TRUE(md.download("demo"));
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    EXPECT_TRUE(md.error("demo").contains("HTTP 404")) << md.error("demo").toStdString();
    EXPECT_FALSE(md.error("demo").contains("stopped at")) << md.error("demo").toStdString();
    const QString part = tmp.path() + "/models/demo_pkg/weights.bin.part";
    EXPECT_EQ(QFileInfo(part).size(), 0);   // not the 700 bytes of the page
    // The server is back: the very next try installs it (it took three before).
    http.status = 200;
    http.body = weights;
    ASSERT_TRUE(md.download("demo"));
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    EXPECT_EQ(md.error("demo"), "");
    EXPECT_EQ(md.state("demo"), app::InstallState::Installed);
    QSettings().clear();
}

TEST(AppModels, AnErrorOnResumeKeepsWhatWasDownloaded) {
    QSettings().clear();
    QTemporaryDir tmp;
    const QByteArray weights = QByteArray(30000, 'a') + QByteArray(20000, 'b');
    TinyHttp http;
    http.status = 503;
    http.body = "busy";
    const QString part = tmp.path() + "/models/demo_pkg/weights.bin.part";
    QDir().mkpath(tmp.path() + "/models/demo_pkg");
    {
        QFile f(part);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write(weights.left(30000));
    }
    QNetworkAccessManager net;
    QObject owner;
    app::ModelDownloads md(&net, &owner);
    md.set_root(tmp.path() + "/models");
    md.set_models({one_file_model(http.url("weights.bin"), weights)});
    ASSERT_TRUE(md.download("demo"));
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    EXPECT_TRUE(md.error("demo").contains("HTTP 503")) << md.error("demo").toStdString();
    // Header names are case-insensitive, and Qt 6.7 and later send them in lower case.
    EXPECT_TRUE(http.last_request.toLower().contains("range: bytes=30000-")) << http.last_request.constData();
    EXPECT_EQ(QFileInfo(part).size(), 30000);   // still there to resume from
    // 416: the part no longer fits the server's file, so it is emptied.
    http.status = 416;
    http.body.clear();
    ASSERT_TRUE(md.download("demo"));
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    EXPECT_TRUE(md.error("demo").contains("HTTP 416")) << md.error("demo").toStdString();
    EXPECT_EQ(QFileInfo(part).size(), 0);
    QSettings().clear();
}

TEST(AppModels, AWholePartIsCheckedNotDownloadedAgain) {
    QSettings().clear();
    QTemporaryDir tmp;
    const QByteArray weights(50000, 'w');
    TinyHttp http;
    http.body = weights;
    const QString part = tmp.path() + "/models/demo_pkg/weights.bin.part";
    QDir().mkpath(tmp.path() + "/models/demo_pkg");
    {
        QFile f(part);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write(weights);
    }
    QNetworkAccessManager net;
    QObject owner;
    app::ModelDownloads md(&net, &owner);
    md.set_root(tmp.path() + "/models");
    md.set_models({one_file_model(http.url("weights.bin"), weights)});
    ASSERT_TRUE(md.download("demo"));
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    EXPECT_EQ(md.error("demo"), "");
    EXPECT_EQ(md.state("demo"), app::InstallState::Installed);
    EXPECT_EQ(http.requests, 0);   // nothing was asked of the server
    EXPECT_FALSE(QFileInfo::exists(part));
    // A whole part that does not check is dropped and the file fetched fresh, in the same try.
    md.cancel("demo");
    QFile::remove(tmp.path() + "/models/demo_pkg/weights.bin");
    {
        QFile f(part);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write(QByteArray(50000, 'z'));
    }
    ASSERT_TRUE(md.download("demo"));
    ASSERT_TRUE(wait_for([&] { return md.active().isEmpty(); }));
    EXPECT_EQ(md.error("demo"), "");
    EXPECT_EQ(md.state("demo"), app::InstallState::Installed);
    EXPECT_EQ(http.requests, 1);
    QFile got(tmp.path() + "/models/demo_pkg/weights.bin");
    ASSERT_TRUE(got.open(QIODevice::ReadOnly));
    EXPECT_EQ(got.readAll(), weights);
    QSettings().clear();
}

// ── 1.2.6 (18 Nov 2026): user feedback on 1.2.5 ─────────────────────────────

namespace {

// The text a widget draws, when it would not fit in the width it was given.
std::vector<std::string> cut_texts(QWidget* root, const QWidget* window) {
    std::vector<std::string> cut;
    for (auto* b : root->findChildren<QAbstractButton*>()) {
        if (!b->isVisibleTo(window) || b->text().isEmpty() || b->width() <= 0) continue;
        if (dynamic_cast<app::CheckRow*>(b->parentWidget())) continue;
        const int need = b->fontMetrics().horizontalAdvance(b->text().split('\n').first());
        if (need > b->width()) cut.push_back(b->objectName().toStdString() + " \"" + b->text().toStdString() + "\"");
    }
    for (auto* l : root->findChildren<QLabel*>()) {
        if (!l->isVisibleTo(window) || l->wordWrap() || l->text().isEmpty() || l->width() <= 0) continue;
        if (l->textFormat() == Qt::RichText || l->text().contains('<') || l->text().contains('\n')) continue;
        const int need = l->fontMetrics().horizontalAdvance(l->text());
        if (need > l->width() + 1) cut.push_back(l->objectName().toStdString() + " \"" + l->text().toStdString() + "\"");
    }
    return cut;
}

}  // namespace

// Item 1: Full's Deliver column is cards in the order a delivery is decided, not one wall.
TEST(AppDeliver, FullModeIsCardsInTheOrderADeliveryIsDecided) {
    Window win("tab_deliver");
    auto card_of = [&](const char* id) {
        QWidget* x = win.get(id);
        EXPECT_NE(x, nullptr) << id;
        while (x && x->property("role").toString() != "card") x = x->parentWidget();
        return x;
    };
    // Each control lives in its own card.
    EXPECT_EQ(card_of("deliverSource"), win.get("deliverCard"));
    EXPECT_EQ(card_of("deliverGamut"), win.get("deliverCard"));
    EXPECT_EQ(card_of("deliverNote"), win.get("deliverCard"));
    EXPECT_EQ(card_of("containerField"), win.get("deliverSignalCard"));
    EXPECT_EQ(card_of("deliverMattes"), win.get("deliverExtrasCard"));
    EXPECT_EQ(card_of("deliverBrackets"), win.get("deliverExtrasCard"));
    EXPECT_EQ(card_of("deliverAiFill"), win.get("deliverAiCard"));
    EXPECT_EQ(card_of("deliverAiPreview"), win.get("reconAiCard"));   // 21 Nov 2026: Reconstruct's AI generation
    EXPECT_EQ(card_of("anchor"), win.get("deliverAnalyticOptions"));
    // Top to bottom: Format, The file, Extras, the analytic master, Render.
    std::vector<int> ys;
    for (const char* id : {"deliverCard", "deliverSignalCard", "deliverExtrasCard", "deliverAnalyticOptions"}) {
        ASSERT_TRUE(win.shown(win.get(id))) << id;
        ys.push_back(win.box(win.get(id))[1]);
    }
    ys.push_back(win.box(card_of("btnMaster"))[1]);
    EXPECT_TRUE(std::is_sorted(ys.begin(), ys.end()));
    // The AI fill card comes and goes with its switch: never an empty card.
    EXPECT_EQ(win.shown(win.get("deliverAiCard")), win.shown(win.get("deliverAiFill")));
    // The AI generation card (Reconstruct): whether it is set up first, then the prompt, then Preview; the tuning last.
    auto* box = win.get("deliverAiFillOptions");
    auto* bv = qobject_cast<QVBoxLayout*>(box->layout());
    ASSERT_NE(bv, nullptr);
    auto at = [&](const char* id) {
        QWidget* x = win.get(id);
        while (x && x->parentWidget() != box) x = x->parentWidget();
        return bv->indexOf(x);
    };
    EXPECT_LT(at("deliverAiSetup"), at("deliverAiPromptHighlight"));
    EXPECT_LT(at("deliverAiSetupButton"), at("deliverAiPromptHighlight"));
    EXPECT_LT(at("deliverAiPromptHighlight"), at("deliverAiPreview"));
    EXPECT_LT(at("deliverAiPreview"), at("deliverAiAdvanced"));
    EXPECT_EQ(at("deliverAiAdvancedBox"), bv->count() - 1);
}

// Item 2: what only reports is drawn as information and holds nothing to edit.
TEST(AppLayout, ReadOnlyCardsAreMarkedAndHoldNoControls) {
    Window win("tab_deliver");
    std::set<std::string> info;
    for (auto* c : win.w.findChildren<QWidget*>()) {
        if (c->property("kind").toString() != "info") continue;
        info.insert(c->objectName().toStdString());
        bool tagged = false;
        for (auto* l : c->findChildren<QLabel*>())
            tagged = tagged || (l->property("role").toString() == "ro-tag" && l->text() == "Read-only");
        EXPECT_TRUE(tagged) << c->objectName().toStdString();
        EXPECT_FALSE(c->toolTip().isEmpty() && c->objectName() == "deliverSignalCard");
        for (auto* x : c->findChildren<QWidget*>()) {
            const bool editable = qobject_cast<QAbstractButton*>(x) || qobject_cast<QLineEdit*>(x) ||
                                  qobject_cast<QComboBox*>(x) || qobject_cast<QAbstractSpinBox*>(x) ||
                                  qobject_cast<QAbstractSlider*>(x) || dynamic_cast<app::CheckRow*>(x);
            EXPECT_FALSE(editable) << c->objectName().toStdString() << " holds " << x->metaObject()->className();
        }
    }
    for (const char* id : {"deliverSignalCard", "frameStats", "checkSummary"}) EXPECT_TRUE(info.count(id)) << id;
    // ... and a card of controls is never drawn as one.
    for (const char* id : {"deliverCard", "deliverExtrasCard", "deliverAiCard", "deliverAnalyticOptions"})
        EXPECT_NE(win.get(id)->property("kind").toString(), "info") << id;
}

// Item 3: on a 1920 x 1080 screen at 100, 125 and 150 % (logical 1920, 1536, 1280 wide)
// nothing over the picture or in the Deliver column is drawn narrower than its text.
TEST(AppLayout, NoTextIsCutOnA1080pScreen) {
    for (const auto& [wd, ht] : {std::pair{1920, 1050}, std::pair{1536, 830}, std::pair{1280, 690}}) {
        Window win("tab_deliver");
        win.w.resize(wd, ht);
        for (int i = 0; i < 3; ++i) QApplication::processEvents();
        const std::string at = std::to_string(wd) + "x" + std::to_string(ht);
        for (const char* root : {"viewerTools", "deliverFullCards"}) {
            const auto cut = cut_texts(win.get(root), &win.w);
            EXPECT_TRUE(cut.empty()) << at << " " << root << ": " << ::testing::PrintToString(cut);
        }
        EXPECT_EQ(find<QComboBox>(win.w, "vtOcio")->itemText(0), "RUDRA view (nits)");
    }
}

// Item 4: a JPEG's highlight fill smooths its compression noise; any other still does not.
TEST(AppDeliver, ALossySourceGetsTheLossyClipFill) {
    const auto dir = std::filesystem::temp_directory_path() / "rudra_lossy_source";
    std::filesystem::create_directories(dir);
    app::MainWindow w(false);
    EXPECT_FALSE(w.source_is_lossy());   // nothing open
    EXPECT_EQ(w.session_clip_options().smooth_px, 0.0);
    EXPECT_FALSE(w.master_request().lossy_source);
#ifdef RUDRA_HAVE_STILL_DECODE
    w.open_source(QString::fromStdString((decode_dir() / "jpeg_q92_420.jpg").string()));
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    EXPECT_TRUE(w.source_is_lossy());
    EXPECT_GT(w.session_clip_options().smooth_px, 0.0);
    EXPECT_TRUE(w.session_clip_options().hue_order);
    EXPECT_TRUE(w.master_request().lossy_source);   // the master writes what the viewer showed
    w.open_source(QString::fromStdString((decode_dir() / "png8_rgb.png").string()));
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0 && !w.source_is_lossy(); }));
    EXPECT_EQ(w.session_clip_options().smooth_px, 0.0);
    EXPECT_FALSE(w.master_request().lossy_source);
#endif
    std::filesystem::remove_all(dir);
}

// 1.2.6 (user feedback on the colour row: "which box is what?"): every box over the picture has
// its name beside it, in one item; the checks are named as what they mark; a box that does
// nothing is not shown; and every drop-down draws its arrow, so it never reads as a text field.
TEST(AppLayout, TheColourRowSaysWhatEachBoxIs) {
    Window win("full");
    auto group_of = [&](const char* id) {
        QWidget* x = win.get(id);
        EXPECT_NE(x, nullptr) << id;
        return x ? x->parentWidget()->objectName().toStdString() : std::string();
    };
    EXPECT_EQ(group_of("vtOcio"), "vtViewGroup");
    EXPECT_EQ(group_of("vtWorking"), "vtWorkingGroup");
    EXPECT_EQ(group_of("vtOriginal"), "vtOriginalGroup");
    EXPECT_EQ(group_of("vtGamut"), "vtChecksGroup");
    EXPECT_EQ(group_of("vtGamutOf"), "vtChecksGroup");
    EXPECT_EQ(group_of("vtInvalid"), "vtChecksGroup");
    EXPECT_EQ(text_of(win.w, "vtViewGroupLabel"), "View");
    EXPECT_EQ(text_of(win.w, "vtWorkingGroupLabel"), "Working space");
    EXPECT_EQ(text_of(win.w, "vtOriginalGroupLabel"), "SDR shown as");
    EXPECT_EQ(text_of(win.w, "vtChecksGroupLabel"), "Mark");
    EXPECT_EQ(win.w.findChild<QPushButton*>("vtGamut")->text(), "Out of gamut");
    EXPECT_EQ(win.w.findChild<QPushButton*>("vtInvalid")->text(), "Invalid values");
    for (const char* id : {"vtViewGroupLabel", "vtWorkingGroupLabel", "vtOriginalGroupLabel", "vtChecksGroupLabel"})
        EXPECT_FALSE(win.w.findChild<QLabel*>(id)->toolTip().isEmpty()) << id;
    // RUDRA's own view: how the SDR enters an OCIO view does nothing, so it is not offered.
    EXPECT_EQ(find<QComboBox>(win.w, "vtOcio")->currentIndex(), 0);
    EXPECT_FALSE(win.shown(win.get("vtOriginalGroup")));
    // The arrow the sheet draws on a drop-down is in the build.
    EXPECT_TRUE(QFile::exists(":/chrome/combo-arrow.png"));
    EXPECT_TRUE(QFile::exists(":/chrome/combo-arrow@2x.png"));
    EXPECT_TRUE(qApp->styleSheet().contains("QComboBox::down-arrow"));
}

// 1.2.6 (user feedback: "a lot of text in the delivery section"): the Deliver column says what
// each control is and leaves how it works to the tooltip.
TEST(AppDeliver, TheColumnIsShortAndTheRestIsOnHover) {
    Window win("tab_deliver");
    // No switch carries a line of explanation under its name; it is the switch's tooltip.
    int switches = 0;
    for (auto* x : win.get("deliverFullCards")->findChildren<QWidget*>()) {
        auto* row = dynamic_cast<app::CheckRow*>(x);
        if (!row) continue;
        ++switches;
        // 1.2.8: except a greyed-out switch, whose line says why it cannot be used (Deliver's AI fill
        // waits for Reconstruct > AI generation).
        if (row->isEnabled()) EXPECT_FALSE(row->hint()->isVisibleTo(&win.w)) << row->objectName().toStdString();
        else EXPECT_TRUE(row->hint()->text().contains("Reconstruct")) << row->objectName().toStdString();
        EXPECT_FALSE(row->toolTip().isEmpty()) << row->objectName().toStdString();
    }
    EXPECT_GE(switches, 5);
    // Frame number, timecode and reel fold away, closed until opened.
    EXPECT_FALSE(win.shown(win.get("renderTimecode")));
    win.w.findChild<QPushButton*>("renderMore")->click();
    QApplication::processEvents();
    EXPECT_TRUE(win.shown(win.get("renderTimecode")));
    EXPECT_TRUE(win.shown(win.get("renderReel")));
    EXPECT_TRUE(win.shown(win.get("renderStart")));
    win.w.findChild<QPushButton*>("renderMore")->click();
    QSettings().remove("deliver/renderMoreOpen");
    EXPECT_FALSE(win.shown(win.get("renderHint")));
    // One AI fill prompt in sight; the shadow prompt is in Advanced.
    QWidget* adv = win.get("deliverAiAdvancedBox");
    EXPECT_TRUE(adv->isAncestorOf(win.get("deliverAiPromptShadow")));
    EXPECT_TRUE(adv->isAncestorOf(win.get("deliverAiPromptShadowLabel")));
    EXPECT_FALSE(adv->isAncestorOf(win.get("deliverAiPromptHighlight")));
    // Every line of text left in sight is short: at most 90 characters, the rest on hover.
    for (auto* l : win.get("deliverFullCards")->findChildren<QLabel*>()) {
        if (!l->isVisibleTo(&win.w)) continue;
        EXPECT_LE(l->text().size(), 90) << l->objectName().toStdString() << ": " << l->text().toStdString();
    }
}

// ── 1.2.6: a cleaner UI for end users, no function lost ──────────────────────

namespace {
bool inside(QWidget* x, const char* ancestor_id) {
    for (QWidget* p = x ? x->parentWidget() : nullptr; p; p = p->parentWidget())
        if (p->objectName() == QLatin1String(ancestor_id)) return true;
    return false;
}
}  // namespace

// Items 1-4: three buttons over the picture open the overlays, the colour management and the
// exposure extras; every control is still there, still named, and still does what it did.
TEST(AppLayout, TheViewerBarIsThreeButtonsAndNothingIsLost) {
    Window win("full");
    // 1.5 final, second audit: the bar is one click from the pill (its ⋯), and it is all there.
    EXPECT_FALSE(win.shown(win.get("vtOverlays")));
    win.w.findChild<QPushButton*>("pillMore")->click();
    struct ForgetAllControls { ~ForgetAllControls() { QSettings().remove(QStringLiteral("viewer/allControls")); } } forget_all_controls;
    QApplication::processEvents();
    for (const char* id : {"vtOverlays", "vtColourBtn", "vtMore"}) EXPECT_TRUE(win.shown(win.get(id))) << id;
    for (const char* id : {"changesBtn", "inventedBtn", "viewLayer", "vtClamp", "vtClip", "vtRange", "vtChecksGroup"}) {
        EXPECT_TRUE(inside(win.get(id), "vtOverlaysPanel")) << id;
        EXPECT_FALSE(win.shown(win.get(id))) << id;   // until the panel is opened
    }
    // 21 Nov 2026 (user feedback): the AI fill is one button on the viewer's bar, not in Overlays;
    // 24 Nov 2026 (Ahmed): it is there whenever a shot is open (none here), off by default.
    EXPECT_FALSE(inside(win.get("vtAiFill"), "vtOverlaysPanel"));
    EXPECT_TRUE(inside(win.get("vtAiFill"), "hud"));
    EXPECT_FALSE(win.shown(win.get("vtAiFill")));
    for (const char* id : {"vtViewGroup", "vtWorkingGroup", "vtOriginalGroup"}) EXPECT_TRUE(inside(win.get(id), "vtColourBtnPanel")) << id;
    for (const char* id : {"vtGamma", "vtReset", "vtBracket-2", "vtBracket0"}) EXPECT_TRUE(inside(win.get(id), "vtMorePanel")) << id;
    // Opening a panel shows its controls; a check on counts on the button.
    win.w.findChild<QPushButton*>("vtOverlays")->click();
    QApplication::processEvents();
    EXPECT_TRUE(win.get("vtOverlaysPanel")->isVisible());
    EXPECT_TRUE(win.get("vtClip")->isVisible());
    EXPECT_EQ(win.w.findChild<QPushButton*>("vtOverlays")->text(), "Overlays ▾");
    win.w.findChild<QPushButton*>("vtClip")->click();
    EXPECT_TRUE(win.w.session().clip_zebra);
    EXPECT_EQ(win.w.findChild<QPushButton*>("vtOverlays")->text(), "Overlays · 1 ▾");
    win.w.findChild<QPushButton*>("changesBtn")->click();
    EXPECT_TRUE(win.w.session().show_changes);
    EXPECT_EQ(win.w.findChild<QPushButton*>("vtOverlays")->text(), "Overlays · 2 ▾");
    win.get("vtOverlaysPanel")->hide();
    // The colour button names the view in use; the gamma button shows a gamma that is not 1.
    // 1.5 final: one word on the pill, the view in use on hover
    EXPECT_EQ(win.w.findChild<QPushButton*>("vtColourBtn")->text(), QString::fromUtf8("Colour \u25be"));
    EXPECT_TRUE(win.w.findChild<QPushButton*>("vtColourBtn")->toolTip().startsWith("Colour: RUDRA view"));
    win.w.session().set_view_gamma(1.2);
    QApplication::processEvents();
    EXPECT_TRUE(win.w.findChild<QPushButton*>("vtMore")->text().contains("1.20"))
        << win.w.findChild<QPushButton*>("vtMore")->text().toStdString();
    win.w.findChild<QPushButton*>("vtReset")->click();
    EXPECT_EQ(win.w.session().view_gamma, 1.0);
    // Simple keeps its one View menu: no Overlays button there.
    win.w.findChild<QPushButton*>("wsSimple")->click();
    EXPECT_FALSE(win.shown(win.get("vtOverlays")));
    win.w.findChild<QPushButton*>("wsFull")->click();
}

// Items 5-8: the side panels show what is in use.
TEST(AppLayout, TheSidePanelsShowWhatIsInUse) {
    for (const char* k : {"ui/logPanelOpen", "ui/frameStatsOpen"}) QSettings().remove(k);
    Window win("full");
    // The Probe card: there while Probe is on.
    EXPECT_FALSE(win.shown(win.get("probePanelWrap")));
    win.w.findChild<QPushButton*>("probeBtn")->click();
    EXPECT_TRUE(win.shown(win.get("probePanelWrap")));
    win.w.findChild<QPushButton*>("probeBtn")->click();
    EXPECT_FALSE(win.shown(win.get("probePanelWrap")));
    // 1.5: the Log is the panel along the bottom, remembered open or folded. 1.5 final (design audit): folded with
    // nothing to say it is not there at all; View > Log (Ctrl+L) opens it, a click on its bar folds it, and a warning
    // brings the bar back by itself.
    EXPECT_FALSE(win.shown(win.get("logBar")));
    win.w.findChild<QAction*>("showLog")->trigger();
    EXPECT_TRUE(win.shown(win.get("logView")));
    EXPECT_TRUE(QSettings().value("ui/logPanelOpen").toBool());
    QTest::mouseClick(win.get("logBar"), Qt::LeftButton, {}, QPoint(20, 10));
    EXPECT_FALSE(win.shown(win.get("logView")));
    EXPECT_FALSE(win.shown(win.get("logBar")));
    win.w.log_panel()->add("a frame could not be read", app::LogPanel::Level::Warning, "app");
    QApplication::processEvents();
    EXPECT_TRUE(win.shown(win.get("logBar")));
    EXPECT_FALSE(win.shown(win.get("logView")));
    EXPECT_TRUE(win.shown(win.get("frameSummary")));
    EXPECT_FALSE(win.shown(win.get("measA")));
    QTest::mouseClick(win.get("frameStatsFold")->parentWidget(), Qt::LeftButton);
    EXPECT_TRUE(win.get("measA")->isVisibleTo(&win.w));   // empty (no frame yet), but there
    EXPECT_FALSE(win.shown(win.get("frameSummary")));
    for (const char* k : {"ui/logPanelOpen", "ui/frameStatsOpen"}) QSettings().remove(k);
    // The scopes: never chosen, they start open only on a wide screen.
    QSettings().remove("window/scopes");
    app::MainWindow w(false);
    w.resize(1200, 800);
    w.show();
    (void)QTest::qWaitForWindowExposed(&w);
    w.restore_settings();
    EXPECT_EQ(w.session().scopes_open, w.wide_screen());
}

// Item 9: a choice this shot cannot take is not offered (its reason was a greyed button).
TEST(AppDeliver, UnusableChoicesAreNotOffered) {
    Window win("tab_deliver");   // no shot open
    auto* out = find<app::Seg>(win.w, "deliverOutput");
    EXPECT_FALSE(win.shown(out->button("movie")));
    EXPECT_FALSE(win.shown(out->button("sequence")));
    EXPECT_FALSE(out->button("movie")->isEnabled());   // and still refused if reached another way
    EXPECT_FALSE(win.shown(win.get("btnReprocess")));
    EXPECT_FALSE(win.shown(win.get("deliverAiShowMask")));   // the preview's view, once there is a preview
    EXPECT_TRUE(win.shown(win.get("btnBatchAdd")));          // 1.5 final: Full's one action, Add to Batch
    EXPECT_FALSE(win.shown(win.get("btnMaster")));            // every render starts in Batch
}

// Item 10: the settings most shots never touch fold behind "More ▸" in their cards.
TEST(AppLayout, RarelyUsedSettingsFoldAway) {
    for (const char* k : {"ui/recMoreOpen", "ui/sourceMoreOpen", "ui/recCalibrationOpen"}) QSettings().remove(k);
    Window win("full");
    EXPECT_TRUE(inside(win.get("highlightDetail"), "recMoreBox"));
    EXPECT_TRUE(inside(win.get("preserve"), "recMoreBox"));
    EXPECT_FALSE(inside(win.get("strength"), "recMoreBox"));   // Simple's Strength stays in sight
    EXPECT_FALSE(inside(win.get("exposure"), "recMoreBox"));
    EXPECT_TRUE(inside(win.get("sourceReadouts"), "sourceMoreBox"));
    // 1.5 final (6 Dec 2026): Calibrate and Reference are their own folded section, Calibration, at the panel's end.
    for (const char* id : {"calibrate", "reference"}) EXPECT_TRUE(inside(win.get(id), "recCalibrationBox")) << id;
    EXPECT_FALSE(win.shown(win.get("preserve")));
    EXPECT_FALSE(win.shown(win.get("calibrate")));
    win.w.findChild<QPushButton*>("recMore")->click();
    win.w.findChild<QPushButton*>("recCalibration")->click();
    EXPECT_TRUE(win.shown(win.get("preserve")));
    EXPECT_TRUE(win.shown(win.get("calibrate")));
    EXPECT_TRUE(QSettings().value("ui/recMoreOpen").toBool());
    // the order the work goes: Source, Picture health, Reconstruction, Highlights, Reflection, then the folds
    {
        auto top = [&](const char* id) { return win.get(id)->mapTo(&win.w, QPoint(0, 0)).y(); };
        win.w.findChild<QPushButton*>("recCalibration")->setChecked(true);
        QCoreApplication::processEvents();
        EXPECT_LT(top("recSourceTitle"), top("recHealthTitle"));
        EXPECT_LT(top("recHealthTitle"), top("recReconTitle"));
        EXPECT_LT(top("recReconTitle"), top("recHighlightsTitle"));
        EXPECT_LT(top("recHighlightsTitle"), top("recReflectionTitle"));
        EXPECT_LT(top("recReflectionTitle"), top("recCalibration"));
        EXPECT_LT(top("recCalibration"), top("recRegionEv"));
    }
    for (const char* k : {"ui/recMoreOpen", "ui/sourceMoreOpen", "ui/recCalibrationOpen"}) QSettings().remove(k);
    // The long notes under the cards are the cards' tooltips now.
    EXPECT_TRUE(win.get("recSourceCard")->toolTip().contains("analytic inverse of this curve"));
}

// ── 1.2.6: the Media panel (user feedback: "a bin and media section, drag and drop to the viewer") ──

// ---- 1.2.6 (user feedback: "smart bins, what are they for? they do nothing"): a scan on import ----
TEST(Media, AFramesCodesCountClippedAndCrushedButNotBlackBars) {
    QImage f(100, 100, QImage::Format_RGB32);
    f.fill(QColor(120, 120, 120));
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 100; ++x) f.setPixel(x, y, qRgb(0, 0, 0)), f.setPixel(x, 99 - y, qRgb(0, 0, 0));   // bars
    for (int y = 40; y < 50; ++y)
        for (int x = 40; x < 50; ++x) f.setPixel(x, y, qRgb(255, 250, 240));   // 1 % clipped
    for (int y = 60; y < 64; ++y)
        for (int x = 0; x < 50; ++x) f.setPixel(x, y, qRgb(1, 0, 0));          // 200 crushed of 7,600
    const auto c = app::frame_codes(f);
    EXPECT_NEAR(c.clipped_pct, 1.0, 1e-9);
    EXPECT_NEAR(c.crushed_pct, 100.0 * 200 / 7600, 1e-9);
}

TEST(Media, ImportedClipsFillTheSmartBinsByThemselves) {
    QSettings().clear();
    app::MainWindow w(false);
    w.library().clear();
    const auto dir = fresh_dir("media-scan");
    std::filesystem::create_directories(dir);
    QImage sky(160, 90, QImage::Format_RGB32);
    sky.fill(QColor(90, 110, 130));
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 160; ++x) sky.setPixel(x, y, qRgb(255, 255, 255));   // a blown sky
    QImage dark(160, 90, QImage::Format_RGB32);
    dark.fill(QColor(30, 30, 30));
    for (int y = 10; y < 80; ++y)
        for (int x = 10; x < 80; ++x) dark.setPixel(x, y, qRgb(0, 0, 0));        // a crushed corner, not a bar
    QImage plain(160, 90, QImage::Format_RGB32);
    plain.fill(QColor(100, 100, 100));
    const QString a = QString::fromStdString((dir / "sky.png").string()), b = QString::fromStdString((dir / "dark.png").string()),
                  c = QString::fromStdString((dir / "plain.png").string());
    ASSERT_TRUE(sky.save(a) && dark.save(b) && plain.save(c));
    w.media_panel()->imported({a, b, c});
    ASSERT_TRUE(wait_for([&] { return w.media_scans_pending() == 0; }));
    const auto* s = w.library().find(a);
    ASSERT_NE(s, nullptr);
    EXPECT_TRUE(s->scanned());
    EXPECT_NEAR(s->clipped_pct, 100.0 / 3.0, 0.01);
    EXPECT_TRUE(s->clipped);
    EXPECT_FALSE(s->crushed);
    EXPECT_EQ(s->info, "160×90");
    EXPECT_TRUE(w.library().find(b)->crushed);
    EXPECT_FALSE(w.library().find(b)->clipped);
    EXPECT_FALSE(w.library().find(c)->clipped || w.library().find(c)->crushed);
    EXPECT_EQ(w.library().count(app::MediaLibrary::kClipped), 1);
    EXPECT_EQ(w.library().count(app::MediaLibrary::kCrushed), 1);
    // Kept with the library: not scanned again.
    app::MediaLibrary again;
    again.from_json(w.library().to_json());
    EXPECT_NEAR(again.find(a)->clipped_pct, 100.0 / 3.0, 0.01);
    EXPECT_FALSE(app::MediaClip{}.scanned());
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(Media, AMovieIsScannedAtThreePlacesAndGetsAThumbnail) {
    if (!have_ffmpeg()) GTEST_SKIP() << "no ffmpeg";
    const auto path = QString::fromStdString(movie("h264_709_audio.mp4").string());
    int seeks = 0;
    EXPECT_FALSE(app::scan_media_file(path, "ffmpeg", "ffprobe", [&] { return ++seeks < 2; }).ok);
    EXPECT_EQ(seeks, 2);
    seeks = 0;
    const auto s = app::scan_media_file(path, "ffmpeg", "ffprobe", [&] { ++seeks; return true; });
    EXPECT_GE(seeks, 11);
    EXPECT_TRUE(s.ok) << s.error.toStdString();
    EXPECT_EQ(s.frames, 3);
    EXPECT_FALSE(s.thumb.isNull());
    EXPECT_FALSE(s.info.isEmpty());
    EXPECT_FALSE(app::scan_media_file("/nowhere/x.mp4").ok);
}
#endif

TEST(Media, TheLibraryKeepsClipsBinsAndSmartBins) {
    const auto dir = fresh_dir("media-lib");
    std::filesystem::create_directories(dir / "seq");
    for (const char* f : {"a.jpg", "b.png", "c.mov", "shot.rudra"}) std::ofstream(dir / f) << "x";
    const QString d = QString::fromStdString(dir.string());
    app::MediaLibrary lib;
    ASSERT_NE(lib.add(d + "/a.jpg"), nullptr);
    EXPECT_EQ(lib.add(d + "/./a.jpg"), lib.find(d + "/a.jpg"));   // one clip per file
    EXPECT_EQ(lib.add(d + "/shot.rudra"), nullptr);                // a project is not media
    lib.add(d + "/b.png");
    lib.add(d + "/c.mov");
    lib.add(d + "/seq");
    EXPECT_EQ(lib.clips().size(), 4u);
    EXPECT_EQ(lib.clips().front().name(), "seq");   // the newest first
    EXPECT_EQ(lib.find(d + "/c.mov")->kind, "movie");
    EXPECT_EQ(lib.find(d + "/seq")->kind, "folder");
    EXPECT_EQ(lib.find(d + "/seq")->badge(), "SEQ");
    EXPECT_EQ(lib.find(d + "/a.jpg")->badge(), "JPG");
    // Bins: unique names, filing, renaming, deleting (the clips stay).
    const QString fire = lib.create_bin("Fire"), fire2 = lib.create_bin("fire");
    EXPECT_EQ(fire, "Fire");
    EXPECT_EQ(fire2, "fire 2");
    EXPECT_EQ(lib.create_bin(app::MediaLibrary::kAll), "all 2");
    EXPECT_TRUE(lib.file(d + "/a.jpg", fire));
    EXPECT_FALSE(lib.file(d + "/a.jpg", fire));        // no duplicate
    EXPECT_FALSE(lib.file(d + "/a.jpg", "No such bin"));
    lib.file(d + "/c.mov", fire);
    EXPECT_EQ(lib.count(fire), 2);
    EXPECT_EQ(lib.in(fire, "MOV").size(), 1u);         // search, any case
    EXPECT_TRUE(lib.rename_bin(fire, "Fire tests"));
    EXPECT_EQ(lib.count("Fire tests"), 2);
    EXPECT_TRUE(lib.unfile(d + "/c.mov", "Fire tests"));
    EXPECT_EQ(lib.count("Fire tests"), 1);
    // Smart bins fill themselves from what was measured and rendered.
    lib.find(d + "/b.png")->clipped = true;
    lib.find(d + "/seq")->crushed = true;
    lib.find(d + "/a.jpg")->delivered = true;
    EXPECT_EQ(lib.count(app::MediaLibrary::kClipped), 1);
    EXPECT_EQ(lib.count(app::MediaLibrary::kCrushed), 1);
    EXPECT_EQ(lib.count(app::MediaLibrary::kDelivered), 1);
    EXPECT_EQ(lib.count(app::MediaLibrary::kAll), 4);
    // As JSON (the project's and the settings'), back the same.
    app::MediaLibrary back;
    back.from_json(lib.to_json());
    EXPECT_EQ(back.to_json(), lib.to_json());
    EXPECT_TRUE(back.find(d + "/a.jpg")->bins.contains("Fire tests"));
    EXPECT_TRUE(back.delete_bin("Fire tests"));
    EXPECT_TRUE(back.find(d + "/a.jpg")->bins.isEmpty());
    EXPECT_EQ(back.clips().size(), 4u);   // deleting a bin keeps its clips
    EXPECT_TRUE(back.remove(d + "/b.png"));
    EXPECT_EQ(back.clips().size(), 3u);
    EXPECT_TRUE(std::filesystem::exists(dir / "b.png"));   // nothing on disk is touched
}

// 1.5: the shot's timeline travels in the project; a project before has none.
TEST(AppTimeline, AProjectCarriesTheTimeline) {
    Project p;
    p.timeline_json = R"({"in":12,"out":84,"markers":[{"frame":42,"colour":"#0a84ff","note":"sky banding","who":"Ahmed","added":1}]})";
    const auto file = std::filesystem::temp_directory_path() / "timeline.rudra";
    auto back = parse_project(project_json(p, file), file);
    ASSERT_TRUE(back) << back.error().message;
    EXPECT_EQ(nlohmann::json::parse(back->timeline_json), nlohmann::json::parse(p.timeline_json));
    Project old;
    EXPECT_TRUE(parse_project(project_json(old, file), file)->timeline_json.empty());
    EXPECT_FALSE(nlohmann::json::parse(project_json(old, file)).contains("timeline"));
}

TEST(Media, AProjectCarriesItsBins) {
    Project p;
    p.media_json = R"({"bins":["Day 2"],"clips":[{"path":"/x/a.jpg","kind":"still","bins":["Day 2"]}]})";
    const auto file = std::filesystem::temp_directory_path() / "media.rudra";
    auto back = parse_project(project_json(p, file), file);
    ASSERT_TRUE(back) << back.error().message;
    EXPECT_EQ(nlohmann::json::parse(back->media_json), nlohmann::json::parse(p.media_json));
    // A project before 1.2.6 has none, and writes none.
    Project old;
    EXPECT_EQ(project_json(old, file).find("\"media\""), std::string::npos);
    EXPECT_TRUE(parse_project(project_json(old, file), file)->media_json.empty());
}

TEST(Media, ThePanelIsTheLeftRailAndAClipDragsAsItsFile) {
    QSettings().remove("media/library");
    Window win("full");
    EXPECT_TRUE(win.shown(win.get("mediaPanel")));
    for (const char* id : {"shots", "collections", "dropzone", "seqPath"}) EXPECT_FALSE(win.shown(win.get(id))) << id;
    auto* panel = win.w.media_panel();
    auto& lib = win.w.library();
    lib.clear();
    const auto dir = fresh_dir("media-panel");
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "a.jpg") << "x";
    const QString a = QString::fromStdString((dir / "a.jpg").string());
    lib.add(a);
    const QString bin = lib.create_bin("Plates");
    panel->refresh();
    ASSERT_EQ(panel->list()->count(), 1);
    // The drag carries the file (the viewer, the window and other apps take it) and the clip.
    std::unique_ptr<QMimeData> m(static_cast<app::ClipList*>(panel->list())->model()->mimeData(
        {panel->list()->model()->index(0, 0)}));
    ASSERT_TRUE(m);
    ASSERT_EQ(m->urls().size(), 1);
    EXPECT_EQ(QFileInfo(m->urls().front().toLocalFile()), QFileInfo(a));
    EXPECT_TRUE(m->hasFormat(app::ClipList::kMime));
    // Dropped on a bin, it is filed there.
    QWidget* row = win.w.findChild<QWidget*>(QStringLiteral("bin:") + bin);
    ASSERT_NE(row, nullptr);
    QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, m.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(row, &enter);
    EXPECT_TRUE(enter.isAccepted());
    QDropEvent drop(QPointF(5, 5), Qt::CopyAction, m.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(row, &drop);
    EXPECT_TRUE(lib.find(a)->bins.contains(bin));
    QApplication::processEvents();
    panel->show_bin(bin);
    EXPECT_EQ(panel->list()->count(), 1);
    panel->show_bin(app::MediaLibrary::kClipped);
    EXPECT_EQ(panel->list()->count(), 0);
    // Thumbnails or a list; the bin's name and count over them.
    panel->set_list_mode(true);
    EXPECT_EQ(panel->list()->viewMode(), QListView::ListMode);
    panel->set_list_mode(false);
    EXPECT_EQ(panel->list()->viewMode(), QListView::IconMode);
    panel->show_bin(app::MediaLibrary::kAll);
    EXPECT_EQ(text_of(win.w, "mediaBinTitle"), "All media");
    EXPECT_EQ(text_of(win.w, "mediaBinCount"), "1 clip");
    QSettings().remove("media/library");
}

// 1.3.2 (user request): Media's right-click: Import… (videos, images, a box for image sequences), Clear from Media by
// kind, and Clear VRAM.
TEST(Media, ImportBringsASequenceInAsOneClipAndClearTakesAKindOff) {
    QSettings().remove("media/library");
    Window win("full");
    auto* panel = win.w.media_panel();
    auto& lib = win.w.library();
    lib.clear();
    const auto dir = fresh_dir("media-import");
    std::filesystem::create_directories(dir / "seq");
    for (const char* f : {"seq/sh_0001.exr", "seq/sh_0002.exr", "seq/sh_0003.exr", "photo.jpg", "clip.mov"})
        std::ofstream(dir / f) << "x";
    auto q = [&](const char* f) { return QString::fromStdString((dir / f).string()); };
    QStringList notes;
    // The box on: one frame of the sequence (or two) brings its folder in, once.
    const QStringList with = app::media_import_paths({q("seq/sh_0002.exr"), q("seq/sh_0003.exr"), q("photo.jpg"), q("clip.mov")},
                                                     true, &notes);
    ASSERT_EQ(with.size(), 3) << with.join(" | ").toStdString();
    EXPECT_EQ(QFileInfo(with[0]), QFileInfo(q("seq")));
    EXPECT_EQ(notes.size(), 1);
    EXPECT_TRUE(notes.front().contains("3 frames")) << notes.front().toStdString();
    // Off: every image is a clip of its own.
    EXPECT_EQ(app::media_import_paths({q("seq/sh_0002.exr"), q("seq/sh_0003.exr")}, false).size(), 2);
    for (const QString& p : with) lib.add(p);
    lib.add(q("seq/sh_0001.exr"));
    panel->refresh();
    ASSERT_EQ(panel->list()->count(), 4);
    EXPECT_EQ(panel->clear_kind("folder"), 1);   // the sequence
    EXPECT_EQ(panel->clear_kind("movie"), 1);
    EXPECT_EQ(panel->list()->count(), 2);
    EXPECT_EQ(panel->clear_kind({}), 2);         // everything
    EXPECT_EQ(panel->list()->count(), 0);
    EXPECT_TRUE(std::filesystem::exists(dir / "photo.jpg"));   // nothing on disk is touched
    // Clear VRAM says what it did (here no AI fill preview; the studio PC may have the learned engine loaded).
    const QString said = win.w.clear_vram();
    EXPECT_TRUE(said.startsWith("Clear VRAM:")) << said.toStdString();
    EXPECT_FALSE(said.contains("not while")) << said.toStdString();
    std::filesystem::remove_all(dir);
    QSettings().remove("media/library");
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(Media, AClipDroppedOnThePictureOpensAsAShotOfItsOwn) {
    QSettings().remove("media/library");
    Window win("full");
    auto& w = win.w;
    const QString a = png("png8_rgb.png"), b = png("bmp24.bmp");
    w.open_source(a);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    EXPECT_NE(w.library().find(a), nullptr);   // opened, so in Media
    // Drop b's clip on the picture: it replaces the shot (not one more frame of it).
    w.library().add(b);
    w.media_panel()->refresh();
    QWidget* view = win.get("viewer");
    const QPoint at = view->mapTo(&w, view->rect().center());
    EXPECT_FALSE(w.drop_media({b}, QPoint(5, 5)));   // let go anywhere else: nothing opens
    EXPECT_EQ(QFileInfo(app::from_path(w.frames()[0])), QFileInfo(a));
    EXPECT_TRUE(w.drop_media({b}, at));
    ASSERT_TRUE(wait_for([&] { return w.frames().size() == 1 && QFileInfo(app::from_path(w.frames()[0])) == QFileInfo(b); }));
    EXPECT_EQ(QFileInfo(w.media_panel()->list()->item(0)->data(Qt::UserRole).toString()), QFileInfo(b));   // the newest first
    QSettings().remove("media/library");
}
#endif

// 1.2.6: the Media panel's three follow-ups: batch from the panel, several clips at once, and a
// project's bins that survive the project folder being moved.

TEST(Media, ClipsGoToTheBatchQueueWithoutBeingOpened) {
    const auto dir = fresh_dir("media-batch");
    std::filesystem::create_directories(dir / "seq");
    std::filesystem::create_directories(dir / "out");
    std::ofstream(dir / "a.png") << "x";
    std::ofstream(dir / "c.mov") << "x";
    for (const char* f : {"f_0001.png", "f_0002.png", "f_0003.png"}) std::ofstream(dir / "seq" / f) << "x";
    app::MainWindow w(false);
    const auto q0 = w.batch_queue().jobs().size();
    QString why;
    w.findChild<QLineEdit*>("renderDir")->setText("");
    EXPECT_EQ(w.batch_add_media({QString::fromStdString((dir / "a.png").string())}, &why), 0);
    EXPECT_TRUE(why.contains("render folder")) << why.toStdString();
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString((dir / "out").string()));
    const QStringList clips = {QString::fromStdString((dir / "a.png").string()), QString::fromStdString((dir / "c.mov").string()),
                               QString::fromStdString((dir / "seq").string()), QString::fromStdString((dir / "gone.png").string())};
    EXPECT_EQ(w.batch_add_media(clips, &why), 3);   // the missing one is said, not queued
    const auto& jobs = w.batch_queue().jobs();
    ASSERT_EQ(jobs.size(), q0 + 3);
    std::map<std::string, const app::BatchJob*> by;
    for (std::size_t i = q0; i < jobs.size(); ++i) by[jobs[i].shot.title.toStdString()] = &jobs[i];
    ASSERT_TRUE(by.count("a.png") && by.count("c.mov") && by.count("seq"));
    EXPECT_EQ(by["a.png"]->shot.kind, "still");
    EXPECT_EQ(by["c.mov"]->shot.kind, "movie");
    EXPECT_EQ(by["seq"]->shot.kind, "sequence");
    EXPECT_EQ(by["seq"]->shot.sources.size(), 3u);
    EXPECT_NE(by["seq"]->choice.output, "still");   // a folder renders whole
    EXPECT_TRUE(w.frames().empty());                 // nothing was opened
    std::vector<QString> ids;
    for (std::size_t i = q0; i < jobs.size(); ++i) ids.push_back(jobs[i].id);
    w.batch_queue().remove(ids);
}

TEST(Media, AProjectMovedWithItsMediaFindsIt) {
    const auto a = fresh_dir("media-move-a"), b = fresh_dir("media-move-b");
    for (const auto& d : {a, b}) {
        std::filesystem::create_directories(d / "plates");
        std::ofstream(d / "plates" / "sh010.jpg") << "x";
    }
    Project p;
    const QString clip = QString::fromStdString((a / "plates" / "sh010.jpg").generic_string());
    p.media_json = QJsonDocument(QJsonObject{{"bins", QJsonArray{"Day 1"}},
                                             {"clips", QJsonArray{QJsonObject{{"path", clip}, {"kind", "still"}, {"bins", QJsonArray{"Day 1"}}}}}})
                       .toJson(QJsonDocument::Compact).toStdString();
    const std::string text = project_json(p, a / "shot.rudra");
    EXPECT_NE(text.find("\"relative\": \"plates/sh010.jpg\""), std::string::npos) << text;
    // The same project read from another folder (the project and its plates moved together).
    auto moved = parse_project(text, b / "shot.rudra");
    ASSERT_TRUE(moved) << moved.error().message;
    const QJsonObject m = QJsonDocument::fromJson(QByteArray::fromStdString(moved->media_json)).object();
    const QString path = m["clips"].toArray().first().toObject()["path"].toString();
    EXPECT_EQ(QFileInfo(path), QFileInfo(QString::fromStdString((b / "plates" / "sh010.jpg").string())));
    EXPECT_FALSE(m["clips"].toArray().first().toObject().contains("relative"));
    // Not moved: the path as written.
    auto same = parse_project(text, a / "shot.rudra");
    ASSERT_TRUE(same);
    EXPECT_EQ(QFileInfo(QJsonDocument::fromJson(QByteArray::fromStdString(same->media_json)).object()["clips"].toArray().first()
                            .toObject()["path"].toString()),
              QFileInfo(clip));
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(Media, SeveralStillsOpenAsOneShotAndAMovieOrFolderOnItsOwn) {
    QSettings().remove("media/library");
    Window win("full");
    auto& w = win.w;
    const QString a = png("png8_rgb.png"), b = png("bmp24.bmp");
    w.open_media_list({a, b});
    ASSERT_TRUE(wait_for([&] { return w.frames().size() == 2 && w.presented_index() >= 0; }));
    EXPECT_EQ(QFileInfo(app::from_path(w.frames()[0])), QFileInfo(a));
    EXPECT_EQ(QFileInfo(app::from_path(w.frames()[1])), QFileInfo(b));
    // A folder with a still: the folder opens; the still stays selected in Media.
    const auto dir = fresh_dir("media-multi");
    std::filesystem::create_directories(dir / "seq");
    for (const char* f : {"f_0001.png", "f_0002.png"}) std::filesystem::copy_file(decode_dir() / "png8_rgb.png", dir / "seq" / f);
    const QString seq = QString::fromStdString((dir / "seq").string());
    w.library().add(a);
    w.library().add(seq);
    w.media_panel()->refresh();
    w.open_media_list({seq, a});
    ASSERT_TRUE(wait_for([&] { return w.frames().size() == 2 && w.frames()[0].parent_path() == dir / "seq"; }));
    QApplication::processEvents();
    EXPECT_TRUE(w.media_panel()->selected().contains(app::MediaLibrary::clean(a)));
    QSettings().remove("media/library");
}
#endif

// 1.2.6: the QC report beside every render.
// 1.2.6 (readiness report, checklist item 5): the share of a master outside P3-D65, and its verdict.
TEST(QcReport, PixelsOutsideP3AreMeasuredFromTheMasters) {
    const auto dir = fresh_dir("qc-p3");
    std::filesystem::create_directories(dir);
    PlanarBuffer wide(3, 8, 8, 0.18f);
    for (int y = 0; y < 4; ++y)   // the top half: ACEScg's green primary, far outside P3-D65
        for (int x = 0; x < 8; ++x) wide.at(0, y, x) = 0.0f, wide.at(1, y, x) = 1.0f, wide.at(2, y, x) = 0.0f;
    ASSERT_TRUE(rudra::write_acescg_exr(dir / "wide.exr", wide, rudra::Primaries::Ap1, 1.0, {}, true));
    ASSERT_TRUE(rudra::write_aces_exr(dir / "grey.exr", PlanarBuffer(3, 8, 8, 0.18f), rudra::Primaries::Ap1, 1.0, {}, true));
    EXPECT_NEAR(app::qc_out_of_p3_pct(dir / "wide.exr", 1), 50.0, 1e-9);
    EXPECT_NEAR(app::qc_out_of_p3_pct(dir / "grey.exr", 1), 0.0, 1e-9);
    EXPECT_EQ(app::qc_out_of_p3_pct(dir / "missing.exr"), -1);
    app::QcReport r;
    app::QcFrame f;
    f.maxcll = 400;
    f.maxfall = 60;
    f.out_of_p3_pct = 0.4;
    r.frames = {f};
    auto v = app::qc_verdict(r);
    EXPECT_TRUE(v.pass);   // a few pixels: a note
    EXPECT_TRUE(v.notes.join(' ').contains("P3-D65"));
    r.frames.front().out_of_p3_pct = 3.0;
    v = app::qc_verdict(r);
    EXPECT_FALSE(v.pass);
    EXPECT_TRUE(v.reasons.join(' ').contains("outside P3-D65"));
    EXPECT_TRUE(app::qc_html(r, v).contains("Outside P3-D65 %"));
    EXPECT_EQ(app::qc_json(r, v).value("frames").toArray().at(0).toObject().value("out_of_p3_pct").toDouble(), 3.0);
}

// 1.2.7 (multi-role review of 1.2.6): a MaxCLL set by a few pixels wants a look (07V: 4,386 nits
// from a 24-pixel spark, 182 at the 99.99th percentile).
// 1.3 (23 Nov 2026): the AI fill made over a render is in its QC report (written again once the fill is in).
TEST(QcReport, TheAiFillIsReportedAndItsFlaggedFramesWantALook) {
    app::QcReport r;
    r.title = "09V";
    r.output_folder = "/renders";
    app::QcFrame f;
    f.file = "09V.000001";
    f.maxcll = 900;
    f.maxfall = 60;
    r.frames = {f};
    EXPECT_TRUE(app::qc_verdict(r).pass);
    r.ai_fill = QJsonObject{{"fill", "AI fill v4.3 region re-render (experimental)"},
                            {"generated_pct", 11.4},
                            {"frames_total", 97},
                            {"flagged_frames", 0},
                            {"fallback_frames", 0},
                            {"prompt_highlight", "overcast sky over the sea"},
                            {"lora", "/models/rudra_genfill.safetensors"},
                            {"lora_sha256", "406b1dc7b7d3ada5406b"},
                            {"frames", QJsonArray{QJsonObject{{"name", "09V.000048"}, {"generated_pct", 12.9}},
                                                  QJsonObject{{"name", "09V.000001"}, {"generated_pct", 10.1}}}}};
    auto v = app::qc_verdict(r);
    EXPECT_TRUE(v.pass);   // nothing flagged: a note, not a reason
    ASSERT_FALSE(v.notes.isEmpty());
    EXPECT_TRUE(v.notes.join(" ").contains("Contains AI-generated pixels: 11.40 % over 97 frame(s), worst frame 12.90 %"))
        << v.notes.join(" | ").toStdString();
    const QString html = app::qc_html(r, v);
    EXPECT_TRUE(html.contains("<h2>AI fill</h2>"));
    EXPECT_TRUE(html.contains("Pass \u00b7 contains AI fill"));
    EXPECT_TRUE(html.contains("overcast sky over the sea"));
    EXPECT_TRUE(html.indexOf("09V.000048") < html.indexOf("09V.000001", html.indexOf("Most generated")));   // most first
    EXPECT_EQ(app::qc_json(r, v).value("ai_fill").toObject().value("generated_pct").toDouble(), 11.4);
    r.ai_fill["flagged_frames"] = 2;
    r.ai_fill["fallback_frames"] = 1;
    v = app::qc_verdict(r);
    EXPECT_FALSE(v.pass);
    EXPECT_TRUE(v.reasons.join(" ").contains("2 frame(s) of the AI fill were flagged for flicker"));
    EXPECT_TRUE(v.reasons.join(" ").contains("1 frame(s) of the AI fill fell back"));
    r.ai_fill = {};
    EXPECT_TRUE(app::qc_json(r, app::qc_verdict(r)).value("ai_fill").isNull());
}

// 1.3.1 (25 Nov 2026): flicker inside the fill (the shot check's gate T) and the per-region fallback reach the report.
TEST(QcReport, FlickerInsideTheFillAndRegionFallbacksAreReported) {
    app::QcReport r;
    r.title = "04";
    app::QcFrame f;
    f.file = "04.000001";
    f.maxcll = 900;
    f.maxfall = 60;
    r.frames = {f};
    r.ai_fill = QJsonObject{{"generated_pct", 1.2}, {"frames_total", 97}, {"flagged_frames", 0}, {"fallback_frames", 0},
                            {"fill_flicker_p95_ev", 0.094}, {"fill_flicker_limit_ev", 0.10},
                            {"fallback_regions", 0}, {"region_fallback_frames", 0}};
    auto v = app::qc_verdict(r);
    EXPECT_TRUE(v.pass) << v.reasons.join(" | ").toStdString();
    EXPECT_TRUE(app::qc_html(r, v).contains("0.094 stop (limit 0.10)"));
    r.ai_fill["fill_flicker_p95_ev"] = 0.227;   // 04's analytic fill in 1.3.0
    r.ai_fill["fallback_regions"] = 3;
    r.ai_fill["region_fallback_frames"] = 2;
    v = app::qc_verdict(r);
    EXPECT_FALSE(v.pass);
    EXPECT_TRUE(v.reasons.join(" ").contains("The AI fill flickers: 0.227 stop")) << v.reasons.join(" | ").toStdString();
    EXPECT_TRUE(v.reasons.join(" ").contains("3 flickering AI fill region(s) in 2 frame(s) fell back"));
    r.ai_fill["fill_flicker_p95_ev"] = QJsonValue();   // a shot with no still clipped pixels: not measured
    EXPECT_TRUE(app::qc_html(r, app::qc_verdict(r)).contains("not measured"));
}

// 1.3.3 (from 1.5): horizontal stripes inside the fill reach the report.
TEST(QcReport, StripesInsideTheFillAreReported) {
    app::QcReport r;
    r.title = "09V";
    app::QcFrame f;
    f.file = "09V.000001";
    f.maxcll = 900;
    f.maxfall = 60;
    r.frames = {f};
    r.ai_fill = QJsonObject{{"generated_pct", 9.0}, {"frames_total", 97}, {"flagged_frames", 0}, {"fallback_frames", 0},
                            {"fill_flicker_p95_ev", 0.030}, {"fill_flicker_limit_ev", 0.10},
                            {"fill_stripes_max_stops", 0.022}, {"fill_stripes_limit_stops", 0.03}, {"fill_stripes_worst_frame", 8},
                            {"fallback_regions", 0}, {"region_fallback_frames", 0}};
    auto v = app::qc_verdict(r);
    EXPECT_TRUE(v.pass) << v.reasons.join(" | ").toStdString();
    EXPECT_TRUE(app::qc_html(r, v).contains("0.022 stop (limit 0.03)"));
    r.ai_fill["fill_stripes_max_stops"] = 0.085;   // 09V with 8 fill steps (1.3.1)
    r.ai_fill["fill_stripes_worst_frame"] = 72;
    v = app::qc_verdict(r);
    EXPECT_FALSE(v.pass);
    EXPECT_TRUE(v.reasons.join(" ").contains("horizontal stripes: 0.085 stop (limit 0.03), worst at frame 73"))
        << v.reasons.join(" | ").toStdString();
    r.ai_fill["fill_stripes_max_stops"] = QJsonValue();   // a fill too small to tell
    EXPECT_TRUE(app::qc_html(r, app::qc_verdict(r)).contains("the fill is too small to tell"));
}

TEST(QcReport, AMaxCllSetByAFewPixelsWantsALook) {
    app::QcReport r;
    app::QcFrame f;
    f.file = "SH010.0049";
    f.maxcll = 4386;
    f.maxfall = 55;
    r.frames = {f};
    EXPECT_TRUE(app::qc_verdict(r).pass);            // a sidecar from before 1.2.7: nothing to compare with
    r.frames.front().p9998_nits = 182.0;
    auto v = app::qc_verdict(r);
    EXPECT_FALSE(v.pass);
    EXPECT_TRUE(v.reasons.join(' ').contains("set by a few pixels")) << v.reasons.join(' ').toStdString();
    EXPECT_TRUE(v.reasons.join(' ').contains("SH010.0049"));
    EXPECT_EQ(app::qc_json(r, v).value("frames").toArray().at(0).toObject().value("light_p99_98_nits").toDouble(), 182.0);
    r.frames.front().p9998_nits = 1200.0;            // a real bright area: MaxCLL 3.7x its top percentile
    EXPECT_TRUE(app::qc_verdict(r).pass);
    r.frames.front().maxcll = 900;                   // under 1,000 nits: never a speck review
    r.frames.front().p9998_nits = 100.0;
    EXPECT_TRUE(app::qc_verdict(r).pass);
    // The sidecar's value is read back.
    const auto dir = fresh_dir("qc-speck");
    std::filesystem::create_directories(dir);
    {
        QFile j(QString::fromStdString((dir / "a.json").string()));
        ASSERT_TRUE(j.open(QIODevice::WriteOnly));
        j.write(R"({"maxcll_nits": 4386, "maxfall_nits": 55, "peak_nits": 4385.2, "light_p99_98_nits": 181.6})");
    }
    const auto frames = app::qc_frames_from_sidecars({dir / "a.json"});
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_DOUBLE_EQ(frames.front().p9998_nits, 181.6);
}

// 1.2.6 (readiness report, checklist item 4): the learned route on a non-ACES source curve.
TEST(QcReport, TheLearnedRouteOnANonAcesCurveWantsALook) {
    app::QcReport r;
    r.title = "SH020";
    r.transfer = "PQ (Rec.2100)";
    app::QcFrame f;
    f.maxcll = 600;
    f.maxfall = 90;
    r.frames.push_back(f);
    EXPECT_TRUE(app::qc_verdict(r).pass);
    r.curve_mismatch = "BT.1886";
    const auto v = app::qc_verdict(r);
    EXPECT_FALSE(v.pass);
    ASSERT_EQ(v.reasons.size(), 1);
    EXPECT_TRUE(v.reasons.front().contains("BT.1886"));
    EXPECT_TRUE(v.reasons.front().contains("analytic route"));
}

TEST(QcReport, TheChecksSayWhatWantsALook) {
    app::QcReport r;
    r.title = "SH010";
    r.transfer = "PQ (Rec.2100)";
    for (int i = 0; i < 6; ++i) {
        app::QcFrame f;
        f.file = QStringLiteral("SH010.%1").arg(i);
        f.maxcll = 800;
        f.maxfall = 120;
        f.invented_pct = 0.5;
        r.frames.push_back(f);
    }
    EXPECT_TRUE(app::qc_verdict(r).pass);
    r.frames[2].maxfall = 400;                // a one-frame jump in average light
    r.frames[4].maxcll = 1600;                // over the 1000-nit PQ peak
    r.frames[5].invented_pct = 12.0;          // more than 5 % invented
    r.frames[1].bracket_code_delta = 5;       // export differs from the viewer
    const app::QcVerdict v = app::qc_verdict(r, 1000);
    EXPECT_FALSE(v.pass);
    const QString all = v.reasons.join('\n');
    EXPECT_TRUE(all.contains("flicker")) << all.toStdString();
    EXPECT_TRUE(all.contains("1000-nit peak")) << all.toStdString();
    EXPECT_TRUE(all.contains("invented")) << all.toStdString();
    EXPECT_TRUE(all.contains("2 codes")) << all.toStdString();
    EXPECT_TRUE(app::qc_verdict(r, 2000).reasons.join('\n').contains("2000") == false);   // 1600 fits a 2000-nit master
    // The page: the verdict, the numbers and a chart.
    const QString html = app::qc_html(r, v);
    EXPECT_TRUE(html.startsWith("<!DOCTYPE html>"));
    EXPECT_TRUE(html.contains("<b>Review</b>"));
    EXPECT_TRUE(html.contains("<svg"));
    EXPECT_TRUE(html.contains("1,600"));
    // Its look comes from the embedded theme/qc_report.css (no colour in the app's sources).
    EXPECT_TRUE(html.contains(".cll{stroke:"));
    EXPECT_TRUE(html.contains("class=\"cll\""));
    // Written beside the files, never over one.
    const auto dir = fresh_dir("qc-report");
    std::filesystem::create_directories(dir);
    r.output_folder = QString::fromStdString(dir.string());
    const QString a = app::write_qc_report(r), b = app::write_qc_report(r);
    EXPECT_TRUE(a.endsWith("SH010.qc.html"));
    EXPECT_TRUE(b.endsWith("SH010.qc_2.html"));
    // 1.2.6 (checklist item 5): each with its JSON twin, the same verdict and every frame.
    for (const char* name : {"SH010.qc.json", "SH010.qc_2.json"}) {
        QFile jf(QString::fromStdString((dir / name).string()));
        ASSERT_TRUE(jf.open(QIODevice::ReadOnly)) << name;
        const QJsonObject j = QJsonDocument::fromJson(jf.readAll()).object();
        EXPECT_EQ(j.value("schema").toString(), "rudra_qc_v1");
        EXPECT_EQ(j.value("verdict").toString(), "review");
        EXPECT_EQ(j.value("frames").toArray().size(), int(r.frames.size()));
        EXPECT_FALSE(j.value("reasons").toArray().isEmpty());
    }
    // A compressed source is said, not counted against the render.
    app::QcReport ok;
    app::QcFrame f;
    f.maxcll = 300;
    f.maxfall = 50;
    ok.frames = {f};
    ok.lossy_source = true;
    const app::QcVerdict lv = app::qc_verdict(ok);
    EXPECT_TRUE(lv.pass);
    EXPECT_TRUE(lv.notes.join(' ').contains("compressed"));
}

TEST(QcReport, FramesComeFromTheMastersSidecars) {
    const auto dir = fresh_dir("qc-sidecars");
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "a.000001.json") << R"j({"maxcll_nits": 1234, "maxfall_nits": 210, "peak_nits": 1234.5, "resolution": [1920, 1080],
        "container": "ACES 2065-1 (AP0)", "transfer": "linear", "invented_pixels": {"invented_pct": 1.25},
        "pixel_classes": {"reconstructed_pct": 7.5, "generated_pct": 0.0},
        "brackets": {"preview_vs_export": {"max_code_delta": 1}}})j";
    std::ofstream(dir / "notes.json") << R"({"something": "else"})";   // not a master's: skipped
    QString container, transfer;
    const auto frames = app::qc_frames_from_sidecars({dir / "a.000001.json", dir / "notes.json", dir / "missing.json"}, &container, &transfer);
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].maxcll, 1234);
    EXPECT_EQ(frames[0].maxfall, 210);
    EXPECT_EQ(frames[0].resolution, QString::fromUtf8("1920×1080"));
    EXPECT_DOUBLE_EQ(frames[0].invented_pct, 1.25);
    EXPECT_DOUBLE_EQ(frames[0].reconstructed_pct, 7.5);
    EXPECT_EQ(frames[0].bracket_code_delta, 1);
    EXPECT_EQ(container, "ACES 2065-1 (AP0)");
    EXPECT_EQ(transfer, "linear");
}

// 1.2.6: each clip keeps its own settings, in versions; copy and paste between clips.
TEST(Media, EachClipKeepsItsOwnSettingsInVersions) {
    QSettings().remove("media/library");
    app::MainWindow w(false);
    auto& lib = w.library();
    lib.clear();
    const auto dir = fresh_dir("media-settings");
    std::filesystem::create_directories(dir);
    for (const char* f : {"a.png", "b.png", "c.png"}) std::ofstream(dir / f) << "x";
    const QString a = QString::fromStdString((dir / "a.png").string()), b = QString::fromStdString((dir / "b.png").string()),
                  c = QString::fromStdString((dir / "c.png").string());
    for (const QString& p : {a, b, c}) lib.add(p);
    // A's settings: exposure +1. Stored as v1; then +2 as v2; v1 comes back with a click.
    w.session().exposure_press();
    w.session().exposure_input(1.0);
    const QJsonObject one = w.clip_settings_now();
    lib.find(a)->set_settings(one);
    EXPECT_EQ(lib.find(a)->version_name(), "v1");
    w.session().exposure_press();
    w.session().exposure_input(2.0);
    lib.find(a)->add_version(w.clip_settings_now());
    EXPECT_EQ(lib.find(a)->version_name(), "v2");
    EXPECT_TRUE(w.apply_clip_settings(lib.find(a)->versions.at(0).toObject().value("settings").toObject()));
    EXPECT_DOUBLE_EQ(w.session().grade.exposure_ev, 1.0);
    w.session().undo();   // one undo step
    EXPECT_DOUBLE_EQ(w.session().grade.exposure_ev, 2.0);
    // Paste to several clips: each gets them in its version in use (v1 when it had none).
    w.paste_clip_settings({b, c}, one);
    EXPECT_EQ(lib.find(b)->settings(), one);
    EXPECT_EQ(lib.find(c)->version_name(), "v1");
    // The versions travel with the library (the project and the settings).
    app::MediaLibrary back;
    back.from_json(lib.to_json());
    EXPECT_EQ(back.find(a)->versions.size(), 2);
    EXPECT_EQ(back.find(a)->version, 1);
    EXPECT_EQ(back.find(b)->settings(), one);
    QSettings().remove("media/library");
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(Media, OpeningAClipBringsBackItsSettings) {
    QSettings().remove("media/library");
    Window win("full");
    auto& w = win.w;
    const QString a = png("png8_rgb.png"), b = png("bmp24.bmp");
    w.open_media(a);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    w.session().exposure_press();
    w.session().exposure_input(1.5);
    w.open_media(b);   // a leaves with its +1.5; b has none of its own, so it keeps the session's
    ASSERT_TRUE(wait_for([&] { return QFileInfo(app::from_path(w.frames()[0])) == QFileInfo(b); }));
    EXPECT_EQ(w.library().find(a)->version_name(), "v1");
    w.session().exposure_press();
    w.session().exposure_input(-0.5);
    w.open_media(a);   // back to a: its own +1.5
    ASSERT_TRUE(wait_for([&] { return QFileInfo(app::from_path(w.frames()[0])) == QFileInfo(a); }));
    EXPECT_DOUBLE_EQ(w.session().grade.exposure_ev, 1.5);
    w.open_media(b);
    ASSERT_TRUE(wait_for([&] { return QFileInfo(app::from_path(w.frames()[0])) == QFileInfo(b); }));
    EXPECT_DOUBLE_EQ(w.session().grade.exposure_ev, -0.5);   // and b its own
    QSettings().remove("media/library");
}
#endif

// 1.2.6: the fire JPEG's fix for footage: an 8-bit H.264 movie is a lossy source; ProRes is not.
TEST(Media, An8BitH264MovieIsALossySource) {
    // Outside RUDRA_HAVE_STILL_DECODE, where have_ffmpeg() is not (CI's Qt shell builds without OpenCV).
    if (!rudra::find_executable("ffmpeg") || !rudra::find_executable("ffprobe")) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const auto dir = fresh_dir("lossy-movie");
    std::filesystem::create_directories(dir);
    const QString h264 = QString::fromStdString((dir / "a.mp4").string()), prores = QString::fromStdString((dir / "b.mov").string());
    for (const auto& [out, codec] : {std::pair{h264, QStringList{"-c:v", "libx264", "-pix_fmt", "yuv420p"}},
                                     std::pair{prores, QStringList{"-c:v", "prores_ks", "-pix_fmt", "yuv422p10le"}}}) {
        QProcess p;
        p.start("ffmpeg", QStringList{"-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=size=64x36:rate=24", "-t", "0.2"} + codec + QStringList{out});
        ASSERT_TRUE(p.waitForFinished(30000));
        if (p.exitCode() != 0) GTEST_SKIP() << "this ffmpeg cannot write " << codec.join(' ').toStdString();
    }
    app::MainWindow w(false);
    EXPECT_TRUE(w.movie_is_lossy(h264));
    EXPECT_FALSE(w.movie_is_lossy(prores));
}

// 1.2.6 (readiness report item 6): the AI fill's disclosure record.
TEST(GenFill, TheDisclosureRecordSaysWhatWasGeneratedAndHow) {
    const QJsonObject g = QJsonDocument::fromJson(R"({
        "master": "D:/shot/exr", "contract": "fill_clipped_only",
        "model": {"base": "Wan2.1-VACE-1.3B", "lora": "rudra_v3.safetensors", "lora_sha256": "ab12"},
        "settings": {"prompt_highlight": "overcast sky", "prompt_shadow": "", "seed": 7, "steps": 20},
        "stats": {"frames": 2, "generated_fraction": 0.0125, "flagged_frames": 1, "fallback_frames": 0},
        "frames": [{"name": "f.0001.exr", "generated_fraction": 0.01, "flagged": false, "fell_back": false},
                   {"name": "f.0002.exr", "generated_fraction": 0.015, "flagged": true, "fell_back": false}],
        "release_authorized": false})").object();
    const QJsonObject d = rudra::app::genfill_disclosure(g, "Learned ACES 2.0", "1.2.6");
    EXPECT_EQ(d.value("schema").toString(), QStringLiteral("rudra_ai_disclosure_v1"));
    EXPECT_TRUE(d.value("generated_content").toBool());
    EXPECT_TRUE(d.value("fill").toString().contains("v3"));
    EXPECT_EQ(d.value("lora_sha256").toString(), QStringLiteral("ab12"));
    EXPECT_EQ(d.value("seed").toInt(), 7);
    EXPECT_NEAR(d.value("generated_pct").toDouble(), 1.25, 1e-9);
    ASSERT_EQ(d.value("frames").toArray().size(), 2);
    EXPECT_NEAR(d.value("frames").toArray()[1].toObject().value("generated_pct").toDouble(), 1.5, 1e-9);
    EXPECT_TRUE(d.value("frames").toArray()[1].toObject().value("flagged_flicker").toBool());
    EXPECT_TRUE(rudra::app::genfill_disclosure_line(d).contains("1.25 %"));

    QJsonObject g4 = g;
    g4["rerender"] = QJsonObject{{"strength", 0.5}};
    EXPECT_TRUE(rudra::app::genfill_disclosure(g4, "Analytic", "1.2.6").value("fill").toString().contains("v4.3"));
    {   // 1.3: a fill with the v5 LoRA says v5
        QJsonObject g5 = g4, m5 = g4.value("model").toObject();
        m5["lora_sha256"] = QString::fromLatin1(rudra::app::kGenFillV5Sha256);
        g5["model"] = m5;
        EXPECT_EQ(rudra::app::genfill_disclosure(g5, "Analytic", "1.3.0").value("fill").toString(),
                  "AI fill v5 region re-render (experimental)");
    }

    QTemporaryDir tmp;
    EXPECT_TRUE(rudra::app::write_genfill_disclosure(tmp.path(), "Analytic").isEmpty());   // no fill, no record
    QFile f(QDir(tmp.path()).filePath("genfill.json"));
    ASSERT_TRUE(f.open(QIODevice::WriteOnly));
    f.write(QJsonDocument(g).toJson());
    f.close();
    const QString path = rudra::app::write_genfill_disclosure(tmp.path(), "Analytic");
    ASSERT_FALSE(path.isEmpty());
    QFile r(path);
    ASSERT_TRUE(r.open(QIODevice::ReadOnly));
    const QJsonObject back = QJsonDocument::fromJson(r.readAll()).object();
    EXPECT_EQ(back.value("route").toString(), QStringLiteral("Analytic"));
    EXPECT_EQ(back.value("frames_total").toInt(), 2);
}

// 1.2.6 (readiness report item 7): Florence-2 from a folder, offline.
TEST(GenFill, FlorenceFromAFolderBesideTheModelIsPassedToDescribe) {
    QTemporaryDir tmp;
    const std::filesystem::path root = tmp.path().toStdString();
    std::filesystem::create_directories(root / "Wan2.1-VACE-1.3B-diffusers");
    app::GenFillSetup s{"/py", "/repo", root / "Wan2.1-VACE-1.3B-diffusers", "/runs/v3/rudra_genfill.safetensors"};
    QSettings().remove("genfill/florence");
    EXPECT_TRUE(app::genfill_florence_dir(s).empty());   // none: prompts.py fetches it itself
    EXPECT_FALSE(app::genfill_suggest_arguments(s, {}, {"/tmp/f.png"}, true).contains("--describe-model"));

    std::filesystem::create_directories(root / "Florence-2-base");
    QFile c(QString::fromStdString((root / "Florence-2-base" / "config.json").string()));
    ASSERT_TRUE(c.open(QIODevice::WriteOnly));
    c.close();
    EXPECT_EQ(app::genfill_florence_dir(s), root / "Florence-2-base");
    const QStringList a = app::genfill_suggest_arguments(s, {}, {"/tmp/f.png"}, true);
    ASSERT_TRUE(a.contains("--describe-model"));
    EXPECT_EQ(QDir::fromNativeSeparators(a[a.indexOf("--describe-model") + 1]),
              QDir::fromNativeSeparators(QString::fromStdString((root / "Florence-2-base").string())));
    EXPECT_FALSE(app::genfill_suggest_arguments(s, {}, {"/tmp/f.png"}, false).contains("--describe-model"));

    QSettings().setValue("genfill/florence", tmp.path() + "/nowhere");   // a setting with no model is passed over
    EXPECT_EQ(app::genfill_florence_dir(s), root / "Florence-2-base");
    QSettings().remove("genfill/florence");
}

TEST(GenFill, TheSetupDialogInstallsFromAFolderOrZip) {
    app::GenFillSetupDialog d(nullptr);
    auto* from = d.findChild<QPushButton*>("genfillSetupFrom");
    ASSERT_NE(from, nullptr);
    ASSERT_NE(from->menu(), nullptr);
    EXPECT_EQ(from->menu()->actions().size(), 4);
    EXPECT_NE(d.findChild<QLineEdit*>("genfillSetup_florence"), nullptr);
}

// 1.3.2 (end-user report, 27 Nov 2026): the last setup's whole log is one click from the clipboard, once there is one.
TEST(GenFill, TheSetupDialogCopiesTheLastSetupsLog) {
    const QString log = app::from_path(app::genfill_setup_log());
    QFile::remove(log);
    {
        app::GenFillSetupDialog none(nullptr);
        auto* copy = none.findChild<QPushButton*>("genfillSetupCopyLog");
        ASSERT_NE(copy, nullptr);
        EXPECT_TRUE(copy->isHidden());
    }
    QDir().mkpath(QFileInfo(log).absolutePath());
    {
        QFile f(log);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write("== the setup ended: exit code 2\n");
    }
    {
        app::GenFillSetupDialog one(nullptr);
        auto* copy = one.findChild<QPushButton*>("genfillSetupCopyLog");
        ASSERT_NE(copy, nullptr);
        EXPECT_FALSE(copy->isHidden());
    }
    QFile::remove(log);
}

// 1.2.6: Florence-2 (Suggest a prompt) is downloaded with the models the first time: Check this computer
// lists it ticked where AI fill can run, and once it is in, Suggest a prompt uses that folder offline.
// 1.3 (23 Nov 2026): the studio PC has a real Wan base with a Florence-2 beside it (G:\\datasets\\models),
// which the app finds on its own, so "no Florence-2 here" was false there and two tests failed on that PC
// only. A test that needs no Florence-2 points the AI fill's base at an empty stand-in first.
static void stand_in_genfill_base(const QTemporaryDir& tmp) {
    QDir().mkpath(tmp.path() + "/stand_in_base/transformer");
    QFile cfg(tmp.path() + "/stand_in_base/transformer/config.json");
    if (cfg.open(QIODevice::WriteOnly)) cfg.write("{}");
    cfg.close();
    QSettings().setValue("genfill/base", tmp.path() + "/stand_in_base");
}

TEST(AppCheck, FlorenceIsOfferedWithTheModelsAndUsedOnceDownloaded) {
    QSettings().clear();
    QTemporaryDir tmp;
    stand_in_genfill_base(tmp);
    QSettings().setValue("models/indexUrl", QUrl::fromLocalFile(tmp.path() + "/none.json").toString());
    // Its files are trusted from the published list: every SHA-256 is compiled in.
    EXPECT_TRUE(app::is_known_model_file("62f3e696da74f8869a68ddb529a9b3e14eb25b21c592cb3dea6179bf944df6a0"));   // model.safetensors
    EXPECT_TRUE(app::is_known_model_file("2a4dfe9885d183da121f239ada734bd700ee6908b650a7a25ab32eb104fe1d7a"));   // config.json
    app::MainWindow w(false);
    auto* md = w.model_downloads();
    md->set_root(tmp.path() + "/models");
    QSettings().setValue("models/downloadRoot", tmp.path() + "/models");
    auto models = *app::parse_model_index(served_index(tmp.path() + "/src", "{}", QByteArray(100000, 'f')));
    models[0].id = "florence2_base";
    models[0].title = "Florence-2 base";
    models[0].kind = "florence";
    models[0].folder = "Florence-2-base";
    md->set_models(models);
    w.run("system-check");
    auto* d = find<app::SystemCheckDialog>(w, "systemCheck");
    ASSERT_NE(d, nullptr);
    app::MachineFacts f;
    f.windows = true;
    f.os = "Windows 11";
    f.windows_build = 26100;
    f.cpu_arch = "x86_64";
    // First a computer with no GPU, as a CI runner reads itself: Florence-2 is off and cannot be ticked.
    f.gpus = std::vector<app::GpuFact>{};
    f.ram_gb = 64;
    f.free_gb = 500;
    d->set_facts(f);
    ASSERT_NE(d->findChild<QCheckBox*>("checkTick_florence2_base"), nullptr);
    EXPECT_FALSE(d->findChild<QCheckBox*>("checkTick_florence2_base")->isEnabled());
    // That was no choice of the user's: on a computer that can run it, it is ticked (19 Nov 2026).
    f.gpus = std::vector<app::GpuFact>{{"NVIDIA GeForce RTX 4090", 24.0}};
    f.ram_gb = 64;
    f.free_gb = 500;
    d->set_facts(f);
    auto* tick = d->findChild<QCheckBox*>("checkTick_florence2_base");
    ASSERT_NE(tick, nullptr);
    EXPECT_TRUE(tick->isChecked());   // ticked the first time, with the learned model
    d->install_selected();
    ASSERT_TRUE(wait_for([&] { return md->state("florence2_base") == app::InstallState::Installed && md->active().isEmpty(); }));
    QApplication::processEvents();
    const QString folder = tmp.path() + "/models/Florence-2-base";
    EXPECT_EQ(QDir::cleanPath(QSettings().value("genfill/florence").toString()), QDir::cleanPath(folder));
    // The folder holds the served test files, not a config.json: the download-root search is checked on its own.
    QSettings().remove("genfill/florence");
    QFile cfg(folder + "/config.json");
    ASSERT_TRUE(cfg.open(QIODevice::WriteOnly));
    cfg.close();
    EXPECT_EQ(QDir::cleanPath(app::from_path(app::genfill_florence_dir({}))), QDir::cleanPath(folder));
    QSettings().clear();
}

// 1.2.6: Florence-2 downloads from the internet before the published list names it: the app knows it
// (pinned revision, every file's SHA-256 compiled in), and AI fill setup has a button for it.
TEST(AppCheck, FlorenceIsOfferedWhenTheModelListCannotBeRead) {
    // First run offline from fxtdstudios.com: Florence-2 comes from Hugging Face, so it is still offered.
    QSettings().clear();
    QTemporaryDir tmp;
    QNetworkAccessManager net;
    QObject owner;
    app::ModelDownloads md(&net, &owner);
    md.fetch_index(QUrl::fromLocalFile(tmp.path() + "/missing.json").toString());
    ASSERT_TRUE(wait_for([&] { return !md.fetching(); }));
    EXPECT_FALSE(md.index_status().isEmpty());
    ASSERT_EQ(md.models().size(), 1u);
    EXPECT_EQ(md.models().front().kind, "florence");
    md.fetch_index(QUrl::fromLocalFile(tmp.path() + "/missing.json").toString());   // a retry adds no second copy
    ASSERT_TRUE(wait_for([&] { return !md.fetching(); }));
    EXPECT_EQ(md.models().size(), 1u);
    // Check this computer lists it, and still says why the rest of the list is missing.
    QSettings().setValue("models/indexUrl", QUrl::fromLocalFile(tmp.path() + "/missing.json").toString());
    app::MainWindow w(false);
    w.model_downloads()->set_models(md.models());
    w.run("system-check");
    auto* d = find<app::SystemCheckDialog>(w, "systemCheck");
    ASSERT_NE(d, nullptr);
    EXPECT_NE(d->findChild<QCheckBox*>("checkTick_florence2_base"), nullptr);
    EXPECT_NE(d->findChild<QLabel*>("checkPartsStatus"), nullptr);
}

TEST(GenFill, FlorenceIsDownloadableWithoutThePublishedList) {
    QSettings().clear();
    const auto built = app::builtin_models();
    ASSERT_EQ(built.size(), 1u);
    const app::RemoteModel& f = built.front();
    EXPECT_EQ(f.kind, "florence");
    EXPECT_EQ(f.folder, "Florence-2-base");
    EXPECT_EQ(f.files.size(), 13u);
    for (const auto& file : f.files) {
        EXPECT_TRUE(app::is_known_model_file(file.sha256)) << file.path.toStdString();
        EXPECT_TRUE(file.url.startsWith("https://huggingface.co/florence-community/Florence-2-base/resolve/00921df66db7"));
    }
    EXPECT_EQ(app::known_models(built).size(), 1u);   // what the published-list filter keeps
    // A list without it gets it; a list that has one keeps its own.
    std::vector<app::RemoteModel> list;
    app::add_missing_builtins(list);
    ASSERT_EQ(list.size(), 1u);
    app::add_missing_builtins(list);
    EXPECT_EQ(list.size(), 1u);
    app::RemoteModel own = f;
    own.id = "florence_published";
    std::vector<app::RemoteModel> published{own};
    app::add_missing_builtins(published);
    EXPECT_EQ(published.size(), 1u);
    // AI fill setup offers the download while no Florence-2 is found.
    QTemporaryDir tmp;
    stand_in_genfill_base(tmp);
    QSettings().setValue("models/downloadRoot", tmp.path());
    app::MainWindow w(false);
    app::GenFillSetupDialog d(&w);
    auto* get = d.findChild<QPushButton*>("genfillGetFlorence");
    ASSERT_NE(get, nullptr);
    EXPECT_FALSE(get->isHidden());
    auto* md = w.model_downloads();
    md->ensure_builtin();
    EXPECT_NE(md->model(app::kFlorenceModelId), nullptr);
    QSettings().clear();
}

#ifdef RUDRA_HAVE_STILL_DECODE
// Code review, 19 Nov 2026: stills opened together are a clip each. Closing stores the clip on screen
// (it was lost: the shot was cleared first), and stepping between them brings each one's grade back.
TEST(Media, StillsOpenedTogetherKeepTheirOwnSettings) {
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    const QString a = png("png8_rgb.png"), b = png("bmp24.bmp");
    auto ev_of = [&](const QString& p) {
        return w.library().find(p)->settings().value("grade").toObject().value("exposure_ev").toDouble();
    };
    w.open_media(a);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    w.session().exposure_press();
    w.session().exposure_input(1.5);
    w.run("close");   // stored as it closes
    EXPECT_DOUBLE_EQ(ev_of(a), 1.5);
    w.open_media(b);
    ASSERT_TRUE(wait_for([&] { return QFileInfo(app::from_path(w.frames()[0])) == QFileInfo(b); }));
    w.session().exposure_press();
    w.session().exposure_input(-0.5);
    // Both, as one shot: the first comes up with its own grade.
    w.open_media_list({a, b});
    ASSERT_TRUE(wait_for([&] { return w.frames().size() == 2 && w.presented_index() == 0; }));
    EXPECT_DOUBLE_EQ(ev_of(b), -0.5);   // b was stored as the stills replaced it
    EXPECT_DOUBLE_EQ(w.session().grade.exposure_ev, 1.5);
    w.run("next");
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 1; }));
    EXPECT_DOUBLE_EQ(w.session().grade.exposure_ev, -0.5);
    w.session().exposure_press();
    w.session().exposure_input(0.25);
    w.run("prev");
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    EXPECT_DOUBLE_EQ(w.session().grade.exposure_ev, 1.5);
    EXPECT_DOUBLE_EQ(ev_of(b), 0.25);   // what b had on screen when it was left
    QSettings().remove("media/library");
}

// Code review, 19 Nov 2026: a version keeps its painted masks (it kept only a project's mask file name).
TEST(Media, AVersionKeepsItsPaintedMasks) {
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    const QString a = png("png8_rgb.png");
    w.open_media(a);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    auto set = std::make_shared<MaskSet>();
    set->width = 16;
    set->height = 8;
    auto plane = empty_plane(16, 8);
    for (int i = 0; i < 40; ++i) (*plane)[std::size_t(i)] = 255;
    set->planes[1] = plane;
    w.session().grade.masks = set;
    const int v2 = w.new_clip_version(a);   // v1 keeps the masks, v2 starts from them too
    ASSERT_EQ(v2, 1);
    w.session().grade.masks.reset();       // v2 without them
    ASSERT_TRUE(w.use_clip_version(a, 0));
    ASSERT_TRUE(w.session().grade.masks);
    EXPECT_TRUE(*w.session().grade.masks == *set);
    const QString file = w.library().find(a)->settings().value("grade").toObject().value("masks").toString();   // v1, in use
    EXPECT_TRUE(QFileInfo(file).isAbsolute() && QFileInfo::exists(file)) << file.toStdString();
    ASSERT_TRUE(w.use_clip_version(a, 1));
    EXPECT_FALSE(w.session().grade.masks && !w.session().grade.masks->empty());
    QSettings().remove("media/library");
}
#endif

// Code review, 19 Nov 2026: the QC report says what the render started with, whatever is on screen when it ends.
TEST(QcReport, TheReportIsTheRendersOwnContext) {
    QSettings().clear();
    QTemporaryDir tmp;
    app::MainWindow w(false);
    app::MainWindow::QcContext x;
    x.title = "shot_A";
    x.source = "/plates/A.png";
    x.source_kind = "still";
    x.deliver = w.deliver_effective();
    x.request = QJsonObject{{"exposure_ev", 1.25}};
    w.render_qc_context_ = x;
    const QString path = w.write_render_qc(tmp.path(), {}, "Analytic reconstruction");
    ASSERT_FALSE(path.isEmpty());
    EXPECT_FALSE(w.render_qc_context_.has_value());   // used once
    QFile f(QFileInfo(path).dir().filePath(QFileInfo(path).completeBaseName().section(".qc", 0, 0) + ".qc.json"));
    ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << f.fileName().toStdString();
    const QJsonObject j = QJsonDocument::fromJson(f.readAll()).object();
    EXPECT_EQ(j.value("source").toString(), "/plates/A.png");
    EXPECT_EQ(j.value("title").toString(), "shot_A");
    EXPECT_DOUBLE_EQ(j.value("settings").toObject().value("exposure_ev").toDouble(), 1.25);
    QSettings().clear();
}

#ifdef RUDRA_HAVE_STILL_DECODE   // a movie opens through the frame cache
// 1.3 (23 Nov 2026): opening a limited-range movie measures its codes above white in the background and the
// Source panel says what it found (MainWindow::start_source_whites_probe).
TEST(AppSourceInspection, AMovieWithSuperWhitesIsMeasuredWhenOpened) {
    const auto ffmpeg = rudra::find_executable("ffmpeg");
    if (!ffmpeg || !rudra::find_executable("ffprobe")) GTEST_SKIP() << "FFmpeg and ffprobe required";
    QTemporaryDir tmp;
    const std::filesystem::path dir = tmp.path().toStdString();
    const int w = 64, h = 16, frames = 6;
    std::string yuv;
    for (int f = 0; f < frames; ++f) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) yuv.push_back(char(y < 2 ? 250 : 16 + (219 * x) / (w - 1)));
        yuv.append(std::size_t(w * h / 2), char(128));
    }
    {
        std::ofstream out(dir / "sw.yuv", std::ios::binary);
        out.write(yuv.data(), std::streamsize(yuv.size()));
    }
    const auto movie = dir / "sw.mkv";
    const auto made = rudra::run_process({ffmpeg->string(), "-v", "error", "-nostdin", "-f", "rawvideo", "-pixel_format", "yuv420p",
                                          "-video_size", "64x16", "-framerate", "6", "-color_range", "tv", "-i", (dir / "sw.yuv").string(),
                                          "-c:v", "copy", "-color_range", "tv", "-colorspace", "bt709",   // the codes as written
                                          "-color_trc", "bt709", "-color_primaries", "bt709", movie.string()});
    ASSERT_TRUE(made);
    ASSERT_EQ(made->exit_code, 0) << made->err;
    QSettings().clear();
    app::MainWindow win(false);
    win.open_paths({QString::fromStdString(movie.string())});
    auto* label = win.findChild<QLabel*>("sourceInspection");
    ASSERT_NE(label, nullptr);
    EXPECT_TRUE(wait_for([&] { return label->text().contains("with detail above white"); }, 20000)) << label->text().toStdString();
    QSettings().clear();
}
#endif  // RUDRA_HAVE_STILL_DECODE

// ---- 1.3 (24 Nov 2026): Reconstruct > Clean compression ----
// ---- the playback disk cache (1.5, 4 Dec 2026) ----------------------------------------------------------------

// Half floats: exact for what half holds, near for the rest; shadows in nits keep their precision.
TEST(DiskCache, HalfFloatsRoundTrip) {
    const std::vector<float> in = {0.0f, 1.0f, -2.5f, 0.5f, 65504.0f, 1e-4f, 0.0203f * 10000.0f, 123.456f, 7e-8f, 1e9f};
    std::vector<std::uint16_t> h(in.size());
    std::vector<float> out(in.size());
    app::floats_to_halves(in.data(), h.data(), in.size());
    app::halves_to_floats(h.data(), out.data(), in.size());
    for (int i = 0; i < 5; ++i) EXPECT_FLOAT_EQ(out[std::size_t(i)], in[std::size_t(i)]) << i;
    EXPECT_NEAR(out[5], 1e-4f, 1e-7f);
    EXPECT_NEAR(out[6], 203.0f, 0.1f);
    EXPECT_NEAR(out[7], 123.456f, 0.05f);
    EXPECT_NEAR(out[8], 7e-8f, 3e-8f);   // a denormal
    EXPECT_TRUE(std::isinf(out[9]));
    // many values (the SIMD path and its tail): within half's precision
    std::vector<float> a(1003), b(1003);
    std::vector<std::uint16_t> ah(1003);
    for (int i = 0; i < 1003; ++i) a[std::size_t(i)] = 0.001f * float(i * i) - 3.0f;
    app::floats_to_halves(a.data(), ah.data(), a.size());
    app::halves_to_floats(ah.data(), b.data(), b.size());
    for (int i = 0; i < 1003; ++i) EXPECT_NEAR(b[std::size_t(i)], a[std::size_t(i)], std::fabs(a[std::size_t(i)]) * 1e-3 + 1e-4) << i;
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(Deliver, LearnedTwelveBitMovieUsesTheSelectedEncoder) {
    const auto package = qEnvironmentVariable("RUDRA_TEST_ACES_PACKAGE");
    const auto cli = qEnvironmentVariable("RUDRA_NATIVE_VIDEO");
    if (package.isEmpty() || cli.isEmpty()) GTEST_SKIP() << "Local ONNX model and native CLI required";
    QSettings().clear();
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    QDir dir(tmp.path());
    ASSERT_TRUE(dir.mkdir("frames"));
    for (int i = 1; i <= 2; ++i) {
        QImage image(512, 288, QImage::Format_RGB32);
        image.fill(QColor(20 * i, 140, 200));
        ASSERT_TRUE(image.save(dir.filePath(QString("frames/frame%1.png").arg(i))));
    }
    app::MainWindow w(false);
    app::AcesEngine::Config config;
    config.cli = cli.toStdU16String();
    config.package = package.toStdU16String();
    config.device = "cpu";
    config.runtime = "onnxruntime";
    w.set_aces_viewer(true);
    auto* engine = w.aces_engine();
    ASSERT_TRUE(engine->start(config));
    ASSERT_TRUE(wait_for([&] { return engine->state() != app::AcesEngine::State::Loading; }, 60000));
    ASSERT_EQ(engine->state(), app::AcesEngine::State::Ready) << engine->status_text().toStdString();
    w.open_source(dir.filePath("frames"), true);
    ASSERT_TRUE(wait_for([&] { return w.frame_count() == 2u; }));
    w.set_deliver("source", "aces");
    w.set_deliver("output", "movie");
    w.set_deliver("encoding", "pq");
    w.findChild<QLineEdit*>("renderDir")->setText(tmp.path());
    auto* bits = find<app::Seg>(w, "deliverBits");
    auto* codec = w.findChild<QComboBox*>("deliverCodec");
    ASSERT_TRUE(bits && codec && bits->button("12"));
    EXPECT_EQ(bits->button("12")->isHidden(), !app::movie12_available());
    if (!app::movie12_available()) {
        w.set_deliver("bits", "12"); // Restored selection from a machine with the helper.
        QString why;
        EXPECT_TRUE(w.aces_deliver_request(&why).isEmpty());
        EXPECT_TRUE(why.contains("rudra-12")) << why.toStdString();
    } else {
        bits->button("12")->click();
        ASSERT_EQ(w.deliver_effective().bits, 12);
        for (const auto* id : {"prores4444xq", "dnxhr_444", "dnxhr_hqx"}) {
            const int index = codec->findData(id);
            ASSERT_GE(index, 0);
            codec->activated(index);
            EXPECT_TRUE(codec->currentText().contains("12-bit"));
            auto* file = w.findChild<QLineEdit*>("renderFile");
            ASSERT_TRUE(file);
            const QString suffix = w.deliver_effective().dnx() ? ".mxf" : ".mov";
            file->setText(dir.filePath(QString(id) + suffix));
            emit file->editingFinished();
            EXPECT_EQ(w.deliver_effective().bits, 12);
            EXPECT_EQ(w.deliver_effective().codec, id);
            EXPECT_TRUE(w.findChild<QLabel*>("deliverNote")->text().contains("Experimental"));
            if (const auto path = qEnvironmentVariable("RUDRA_GRAB_DELIVER"); !path.isEmpty()) {
                w.show_tab("deliver");
                w.show();
                for (int width : {1280, 1366, 1920}) {
                    w.resize(width, width == 1920 ? 1080 : 768);
                    QCoreApplication::processEvents();
                    auto* card = w.findChild<QWidget*>("deliverCard");
                    EXPECT_LE(card->width(), card->parentWidget()->width());
                    auto* slider = w.findChild<QSlider*>("pillEv");
                    EXPECT_LT(slider->geometry().right(), w.findChild<QLabel*>("pillEvValue")->x());
                    if (width == 1366) ASSERT_TRUE(card->grab().save(path + "-" + id + ".png"));
                    if (QString(id) == "prores4444xq")
                        ASSERT_TRUE(w.grab().save(path + "-" + QString::number(width) + ".png"));
                }
            }
            w.findChild<QLineEdit*>("renderName")->setText(id);
            const auto req = w.aces_deliver_request();
            ASSERT_EQ(req.value("log_formats").toString(), QString(id) + "_12");
            w.run("master");
            ASSERT_TRUE(wait_for([&] { return !w.aces_delivering(); }, 60000));
            const QString ext = w.deliver_effective().dnx() ? ".mxf" : ".mov";
            EXPECT_GT(QFileInfo(dir.filePath(QString(id) + ext)).size(), 0) << status_of(w).toStdString();
        }
        bits->button("10")->click();
        EXPECT_TRUE(codec->currentText().contains("10-bit"));
    }
    QSettings().clear();
}

TEST(DiskCache, LearnedFrameSurvivesProcessRestartGradeChangeAndUndo) {
    const QString package = qEnvironmentVariable("RUDRA_TEST_ACES_PACKAGE");
    if (package.isEmpty()) GTEST_SKIP() << "set RUDRA_TEST_ACES_PACKAGE and RUDRA_NATIVE_VIDEO for local ONNX verification";
    QSettings().clear();
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const bool restart = qEnvironmentVariableIsSet("RUDRA_TEST_RESTART_DIR");
    const QDir dir(restart ? qEnvironmentVariable("RUDRA_TEST_RESTART_DIR") : tmp.path());
    auto& disk = app::DiskFrameCache::instance();
    disk.set_root(dir.filePath("frames"));
    const auto source = dir.filePath("ramp.png");
    if (!restart) {
        QImage image(144, 96, QImage::Format_RGB32);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                image.setPixel(x, y, qRgb(std::min(255, 2*x), std::min(255, 3*y), (x + y) % 256));
        ASSERT_TRUE(image.save(source));
    }
    app::MainWindow w(false);
    app::AcesEngine::Config config;
    config.cli = qEnvironmentVariable("RUDRA_NATIVE_VIDEO").toStdU16String();
    config.package = package.toStdU16String();
    config.device = "cpu";
    config.runtime = "onnxruntime";
    w.set_aces_viewer(true);
    auto* engine = w.aces_engine();
    ASSERT_TRUE(engine->start(config));
    ASSERT_TRUE(wait_for([&] { return engine->state() != app::AcesEngine::State::Loading; }, 60000));
    ASSERT_EQ(engine->state(), app::AcesEngine::State::Ready) << engine->status_text().toStdString();
    w.open_source(source);
    ASSERT_TRUE(wait_for([&] { return w.aces_shown() == 0 || !w.problem().isEmpty(); }, 60000));
    ASSERT_EQ(w.aces_shown(), 0) << w.problem().toStdString();
    const QString first = w.aces_full_disk_id();
    auto check = [&](const QString& id, bool restored) {
        disk.flush();
        ASSERT_EQ(w.aces_full_disk_id(), id);
        ASSERT_TRUE(disk.has(id, 0));
        EXPECT_EQ(w.aces_from_disk(), restored);
        ASSERT_TRUE(w.aces_preview());
        const auto& b = w.aces_preview()->buffer();
        ASSERT_EQ(b.width(), 144);
        ASSERT_EQ(b.height(), 96);
        QFile ref(dir.filePath(id + ".f32"));
        ASSERT_TRUE(ref.open(restored ? QIODevice::ReadOnly : QIODevice::WriteOnly));
        std::vector<float> expected(b.plane_size());
        const auto bytes = qint64(expected.size() * sizeof(float));
        float peak = 0, delta = 0;
        for (int c = 0; c < 3; ++c) {
            if (!restored) {
                ASSERT_EQ(ref.write(reinterpret_cast<const char*>(b.plane(c)), bytes), bytes);
                continue;
            }
            ASSERT_EQ(ref.read(reinterpret_cast<char*>(expected.data()), bytes), bytes);
            for (std::size_t i = 0; i < expected.size(); ++i) {
                ASSERT_TRUE(std::isfinite(b.plane(c)[i]) && std::isfinite(expected[i]));
                peak = std::max(peak, std::abs(expected[i]));
                delta = std::max(delta, std::abs(expected[i] - b.plane(c)[i]));
            }
        }
        if (restored) {
            ASSERT_GT(peak, 0.0f);
            EXPECT_LT(delta, peak * 0.001f);   // half-float ACEScg, viewed in linear Rec.709
        }
    };
    ASSERT_NO_FATAL_FAILURE(check(first, restart));
    const auto* previous = w.aces_preview();
    w.session().set_region_enabled(true);
    const auto changed = w.aces_full_disk_id();
    ASSERT_NE(first, changed);
    ASSERT_TRUE(wait_for([&] { return previous != w.aces_preview(); }, 30000)) << w.problem().toStdString();
    ASSERT_NO_FATAL_FAILURE(check(changed, restart));
    previous = w.aces_preview();
    w.run("undo");
    ASSERT_TRUE(wait_for([&] { return previous != w.aces_preview(); }, 30000)) << w.problem().toStdString();
    ASSERT_NO_FATAL_FAILURE(check(first, true));
    if (!restart) {
        QProcess child;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("RUDRA_TEST_RESTART_DIR", dir.path());
        child.setProcessEnvironment(env);
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(),
                    {"--gtest_filter=DiskCache.LearnedFrameSurvivesProcessRestartGradeChangeAndUndo"});
        ASSERT_TRUE(child.waitForFinished(120000)) << child.readAll().toStdString();
        ASSERT_EQ(child.exitStatus(), QProcess::NormalExit);
        EXPECT_EQ(child.exitCode(), 0) << child.readAll().toStdString();
    }
    disk.set_root({});
    QSettings().clear();
}
#endif

TEST(DiskCache, AFrameWrittenReadsBackInItsLooksFolder) {
    QTemporaryDir dir;
    QSettings().setValue("cache/diskDir", dir.path());
    QSettings().setValue("cache/diskOn", true);
    auto& c = app::DiskFrameCache::instance();
    c.set_root(dir.path());
    const int W = 37, H = 21;
    PlanarBuffer m(3, H, W), b(3, H, W), sd(3, H, W);
    std::vector<float> codes(std::size_t(W) * H);
    for (int ch = 0; ch < 3; ++ch)
        for (int i = 0; i < W * H; ++i) {
            m.plane(ch)[i] = 1e-6f * float(i + 1) * float(ch + 1);   // the viewer's scale: deep shadows
            b.plane(ch)[i] = 0.0203f;
            sd.plane(ch)[i] = float(i % 256) / 255.0f;
        }
    for (int i = 0; i < W * H; ++i) codes[std::size_t(i)] = float(i % 256);
    app::CachedFrame f{std::make_shared<const NetworkLinearImage>(m), std::make_shared<const NetworkLinearImage>(b),
                       std::make_shared<const SdrImage>(sd), codes};
    const QString id = app::DiskFrameCache::shot_id("look A", dir.filePath("shot.mov"));
    EXPECT_NE(id, app::DiskFrameCache::shot_id("look B", dir.filePath("shot.mov")));
    EXPECT_FALSE(c.has(id, 3));
    c.put(id, 3, f);
    EXPECT_TRUE(c.has(id, 3));   // at once: it is queued
    c.flush();
    EXPECT_TRUE(QFileInfo::exists(dir.path() + "/" + id + "/f000003.rfc"));
    auto r = c.read(id, 3);
    ASSERT_TRUE(r);
    ASSERT_TRUE(r->model && r->base && r->sdr);
    ASSERT_EQ(r->codes.size(), codes.size());
    for (int ch = 0; ch < 3; ++ch)
        for (int i = 0; i < W * H; i += 13) {
            const float want = m.plane(ch)[i];
            EXPECT_NEAR(r->model->buffer().plane(ch)[i], want, want * 1e-3f) << ch << " " << i;   // shadows keep precision
            EXPECT_NEAR(r->sdr->buffer().plane(ch)[i], sd.plane(ch)[i], 1e-3f);
        }
    EXPECT_EQ(r->codes[200], 200.0f);
    EXPECT_EQ(c.count(id, 10), 1);
    EXPECT_GT(c.used_bytes(), 0u);
    // read on a reader thread, back on the GUI thread
    bool got = false;
    c.read_async(id, 3, [&](int index, std::optional<app::CachedFrame> g) { got = index == 3 && g && g->model; });
    ASSERT_TRUE(wait_for([&] { return got; }));
    c.clear();
    EXPECT_FALSE(c.has(id, 3));
    EXPECT_EQ(c.used_bytes(), 0u);
    QSettings().remove("cache/diskDir");
    c.set_root(QString());
}

// Past the limit the folders used longest ago go; the newest stays.
TEST(DiskCache, ThePastLimitShotsUsedLongestAgoGo) {
    QTemporaryDir dir;
    auto& c = app::DiskFrameCache::instance();
    c.set_root(dir.path());
    QSettings().setValue("cache/diskMB", 12);   // about two frames below
    const int W = 512, H = 512;                 // 5.2 MB a frame with its sides
    PlanarBuffer m(3, H, W, 0.01f);
    app::CachedFrame f{std::make_shared<const NetworkLinearImage>(m), std::make_shared<const NetworkLinearImage>(m),
                       std::make_shared<const SdrImage>(PlanarBuffer(3, H, W, 0.5f)), std::vector<float>(std::size_t(W) * H, 1.0f)};
    (void)c.used_bytes();   // known from here on
    const QString old_id = app::DiskFrameCache::shot_id("old", "x"), new_id = app::DiskFrameCache::shot_id("new", "x");
    for (int i = 0; i < 3; ++i) c.put(old_id, i, f);
    c.flush();
    EXPECT_TRUE(QDir(dir.path() + "/" + old_id).exists());   // the only (newest) folder stays, past the limit or not
    QFile stamp(dir.path() + "/" + old_id + "/.used");   // used long ago
    ASSERT_TRUE(stamp.open(QIODevice::WriteOnly | QIODevice::Truncate));
    stamp.write("1");
    stamp.close();
    QFile::setPermissions(dir.path() + "/" + old_id, QFile::permissions(dir.path() + "/" + old_id));
    QTest::qWait(1100);   // the new folder is newer on any file system's clock
    for (int i = 0; i < 3; ++i) c.put(new_id, i, f);
    c.flush();
    EXPECT_FALSE(QDir(dir.path() + "/" + old_id).exists());
    EXPECT_EQ(c.count(new_id, 3), 3);
    EXPECT_FALSE(c.has(old_id, 0));
    c.clear();
    QSettings().remove("cache/diskMB");
    c.set_root(QString());
}

// How fast: a 1080p playback frame (model, baseline, SDR, codes) written and read back. Printed; the bound is loose
// (shared CI disks), the numbers are what matters.
TEST(DiskCache, A1080pFrameReadsBackInMilliseconds) {
    QTemporaryDir dir;
    auto& c = app::DiskFrameCache::instance();
    c.set_root(dir.path());
    const int W = 1920, H = 1080;
    PlanarBuffer m(3, H, W, 0.0203f);
    app::CachedFrame f{std::make_shared<const NetworkLinearImage>(m), std::make_shared<const NetworkLinearImage>(m),
                       std::make_shared<const SdrImage>(PlanarBuffer(3, H, W, 0.5f)), std::vector<float>(std::size_t(W) * H, 1.0f)};
    const QString id = app::DiskFrameCache::shot_id("bench", "x");
    QElapsedTimer t;
    t.start();
    for (int i = 0; i < 8; ++i) c.put(id, i, f);
    c.flush();
    const double write_ms = double(t.nsecsElapsed()) / 8e6;
    t.restart();
    for (int i = 0; i < 8; ++i) ASSERT_TRUE(c.read(id, i));
    const double read_ms = double(t.nsecsElapsed()) / 8e6;
    // in parallel, as playback reads ahead
    t.restart();
    int got = 0;
    for (int i = 0; i < 8; ++i) c.read_async(id, i, [&](int, std::optional<app::CachedFrame> g) { got += g.has_value(); });
    ASSERT_TRUE(wait_for([&] { return got == 8; }));
    const double par_ms = double(t.nsecsElapsed()) / 8e6;
    std::printf("[ disk cache ] 1080p frame (%.1f MB): write %.1f ms, read %.1f ms, read ahead %.1f ms a frame (%.0f fps)\n",
                double(10ull * W * H * 2) / 1048576.0, write_ms, read_ms, par_ms, 1000.0 / par_ms);
    EXPECT_LT(read_ms, 250.0);
    c.clear();
    c.set_root(QString());
}

// The RAM budget follows the machine unless set.
TEST(DiskCache, TheRamBudgetFollowsTheMachine) {
    QSettings().remove("aces/playCacheMB");
    const std::uint64_t gb = 1024ull * 1024 * 1024, b = app::ram_cache_budget_bytes();
    EXPECT_GE(b, 2 * gb);
    EXPECT_LE(b, 32 * gb);
    if (app::physical_memory_bytes() > 0) EXPECT_GT(app::physical_memory_bytes(), gb);
    QSettings().setValue("aces/playCacheMB", 3000);
    EXPECT_EQ(app::ram_cache_budget_bytes(), 3000ull * 1024 * 1024);
    QSettings().remove("aces/playCacheMB");
}

TEST(CleanCompression, TheCommandsMeasureCleanAndKeepTheSource) {
    EXPECT_TRUE(app::clean_filter(0).isEmpty());
    EXPECT_EQ(app::clean_filter(4), "spp=quality=3:qp=4");
    const QStringList movie_probe = app::clean_probe_arguments("D:/video/01V.mp4", 2.5);
    EXPECT_TRUE(movie_probe.contains("-ss"));
    const QString graph = movie_probe.value(movie_probe.indexOf("-filter_complex") + 1);
    EXPECT_TRUE(graph.contains("vstack=inputs=5")) << graph.toStdString();
    for (int qp : {2, 4, 6, 8}) EXPECT_TRUE(graph.contains(QStringLiteral("qp=%1").arg(qp))) << qp;
    EXPECT_TRUE(graph.contains("format=gray"));
    EXPECT_FALSE(app::clean_probe_arguments("D:/stills/a.jpg", -1.0).contains("-ss"));   // a still: no seek
    const QStringList mv = app::clean_movie_arguments("in.mp4", "out.mkv", 4);
    EXPECT_EQ(mv.value(mv.indexOf("-vf") + 1), "spp=quality=3:qp=4");
    EXPECT_EQ(mv.value(mv.indexOf("-c:v") + 1), "ffv1");      // lossless: the cleaned pictures exactly
    EXPECT_EQ(mv.value(mv.indexOf("-fps_mode") + 1), "passthrough");
    EXPECT_EQ(mv.value(mv.indexOf("-enc_time_base:v") + 1), "demux");
    EXPECT_TRUE(mv.contains("0:a?"));                          // the audio, if any, kept
    EXPECT_EQ(mv.value(mv.indexOf("-map_metadata") + 1), "0"); // the timecode kept
    EXPECT_FALSE(mv.contains("-pix_fmt"));                     // the source's own pixel format (10-bit stays 10-bit)
    EXPECT_EQ(mv.last(), "out.mkv");
    const QStringList st = app::clean_still_arguments("in.jpg", "out.png", 2);
    EXPECT_EQ(st.value(st.indexOf("-vf") + 1), "spp=quality=3:qp=2,format=rgb24");
    EXPECT_EQ(st.last(), "out.png");
}

TEST(CleanCompression, AStackIsMeasuredPictureByPicture) {
    const int w = 64, h = 32;
    QByteArray raw(w * h * 2, 0);
    quint32 seed = 7;   // a little noise in both, as in a real frame (flat blocks leave nothing to compare the edges with)
    auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return int((seed >> 24) & 7); };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            raw[y * w + x] = char(40 + ((x / 8) * 13 + (y / 8) * 29) % 90 + rnd());   // blocks: 11.4 here
            raw[w * h + y * w + x] = char(40 + (x + y) / 2 + rnd());                  // smooth: 0.98
        }
    const auto g = app::clean_stack_grids(raw, w, h, 2);
    ASSERT_EQ(g.size(), 2u);
    EXPECT_GT(g[0], 2.0);
    EXPECT_LT(g[1], 1.3);
    EXPECT_TRUE(app::clean_stack_grids(raw, w, h, 3).empty());   // too short a stack: nothing
}

TEST(CleanCompression, TheSidecarSaysWhatWasDoneAndKeepsTheShotLossy) {
    QTemporaryDir tmp;
    const QString copy = QDir(tmp.path()).filePath("01V_clean.mkv");
    {
        QFile f(copy);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write("x");
    }
    EXPECT_FALSE(app::read_clean_sidecar(copy).has_value());
    app::CleanSidecar s{"D:/video/01V.mp4", "spp=quality=3:qp=4", 4, 1.66, 1.06, true, 97, "2026-11-24T14:00:00"};
    ASSERT_TRUE(app::write_clean_sidecar(copy, s));
    EXPECT_EQ(app::clean_sidecar_path(copy), copy + ".rudra_clean.json");
    const auto r = app::read_clean_sidecar(copy);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r->original, "D:/video/01V.mp4");
    EXPECT_EQ(r->qp, 4);
    EXPECT_DOUBLE_EQ(r->grid_before, 1.66);
    EXPECT_DOUBLE_EQ(r->grid_after, 1.06);
    EXPECT_TRUE(r->original_lossy);
    EXPECT_EQ(r->frames, 97);
    s.fill_lossy = false;
    ASSERT_TRUE(app::write_clean_sidecar(copy, s));
    const auto updated = app::read_clean_sidecar(copy);
    ASSERT_TRUE(updated);
    EXPECT_TRUE(updated->original_lossy);
    EXPECT_FALSE(updated->fill_lossy.value_or(true));
    const QString blocked = QDir(tmp.path()).filePath("blocked.mkv");
    ASSERT_TRUE(QDir().mkpath(app::clean_sidecar_path(blocked)));
    EXPECT_FALSE(app::write_clean_sidecar(blocked, s));
    EXPECT_FALSE(app::read_clean_sidecar(blocked));
    EXPECT_EQ(app::clean_sidecar_path(tmp.path()), QDir(tmp.path()).filePath("rudra_clean.json"));   // a folder of stills
    // Two copies of one source at two strengths do not share a folder; the cache is per file and strength.
    EXPECT_NE(app::clean_cache_dir(copy, 2), app::clean_cache_dir(copy, 4));
    app::MainWindow w(false);
    ASSERT_NE(w.action("clean-compression"), nullptr);
    EXPECT_TRUE(w.action("clean-compression")->isCheckable());
    w.run("clean-compression");   // no shot: a message, nothing else
    EXPECT_FALSE(w.action("clean-compression")->isChecked());
}

// ---- 1.3 (24 Nov 2026, Ahmed): Check compression in the Source card, and what it found beside the button ----
#ifdef RUDRA_HAVE_STILL_DECODE
TEST(CleanCompression, TheSourceCardChecksTheShotAndSaysWhatItFound) {
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    auto* row = w.findChild<QWidget*>("sourceCompression");
    auto* btn = w.findChild<QPushButton*>("sourceCheckCompression");
    auto* line = w.findChild<QLabel*>("sourceCompressionStatus");
    ASSERT_NE(row, nullptr);
    ASSERT_NE(btn, nullptr);
    ASSERT_NE(line, nullptr);
    EXPECT_TRUE(row->isHidden());   // no shot, nothing to check
    const QString a = png("png8_rgb.png"), b = png("bmp24.bmp");
    w.open_media(a);   // lossless: no compression artifacts
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    EXPECT_FALSE(row->isHidden());
    EXPECT_EQ(btn->text(), "Check");   // 1.5 final: the Picture health row's word
    EXPECT_TRUE(line->text().isEmpty());   // not checked yet
    btn->click();
    // 1.5 (4 Dec 2026): the pixel check on the frame on screen first; its card goes on to the whole shot's check.
    if (auto* scan = static_cast<app::PixelScanView*>(w.findChild<QWidget*>("pixelScan")); scan && scan->active()) {
        EXPECT_TRUE(line->text().isEmpty());   // nothing measured of the shot yet
        scan->finish_now();
        auto* go = scan->findChild<QPushButton*>("scanGo");
        ASSERT_NE(go, nullptr);
        go->click();
        EXPECT_FALSE(scan->active());
    }
    if (QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty()) {   // the check's own lookup: the picture is measured (30 Nov 2026), and
        // without ffmpeg the card says so, never a false OK
        EXPECT_EQ(line->text(), "Not checked: ffmpeg is not on the PATH");
        EXPECT_EQ(line->property("state").toString(), "warn");
    } else {
        // 1.5 final: the measuring runs off the window's thread (the window stays live): its line arrives a moment later
        EXPECT_TRUE(wait_for([&] { return line->text().startsWith("OK"); }, 60000)) << line->text().toStdString();
        EXPECT_TRUE(line->text().contains("no compression artifacts"));
        EXPECT_EQ(line->property("state").toString(), "ok");
        w.sync_compression_status();   // the same shot: the line stays
        EXPECT_TRUE(line->text().startsWith("OK"));
    }
    w.open_media(b);   // another shot: not checked yet
    ASSERT_TRUE(wait_for([&] { return !w.frames().empty() && QFileInfo(app::from_path(w.frames()[0])) == QFileInfo(b); }));
    w.sync_compression_status();
    EXPECT_TRUE(line->text().isEmpty());
    EXPECT_EQ(btn->text(), "Check");   // 1.5 final: the Picture health row's word
}
#endif

// ---- 1.5 (3 Dec 2026, Ahmed): with Clean skies on, a compressed shot is checked once as it opens ----
#ifdef RUDRA_HAVE_STILL_DECODE
TEST(CleanCompression, CleanSkiesChecksACompressedShotOnceAsItOpens) {
    QSettings().clear();
    struct On {
        On() { app::set_auto_clean_for_tests(true); }
        ~On() { app::set_auto_clean_for_tests(false); }
    } on;
    Window win("full");
    auto& w = win.w;
    auto log_text = [&w] { return w.log_panel()->plain_text(); };
    ASSERT_TRUE(w.session().grade.clean_skies);   // on by default
    ASSERT_NE(w.action("clean-skies"), nullptr);
    EXPECT_TRUE(w.action("clean-skies")->isChecked());
    w.open_media(png("png8_rgb.png"));   // lossless: nothing to check
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    QTest::qWait(100);
    EXPECT_FALSE(log_text().contains("Clean skies: checking"));
    w.open_media(png("jpeg_q92_420.jpg"));   // a JPEG: checked once
    EXPECT_TRUE(wait_for([&] { return log_text().contains("Clean skies: checking"); })) << log_text().toStdString();
    QTest::qWait(200);
    w.sync_compression_status();
    EXPECT_EQ(log_text().count("Clean skies: checking"), 1);
    // Turned off, another compressed shot is left alone.
    w.run("clean-skies");
    EXPECT_FALSE(w.session().grade.clean_skies);
    EXPECT_FALSE(w.master_request().clean_skies);
    const auto copy = std::filesystem::temp_directory_path() / "rudra-clean-skies-off.jpg";
    std::filesystem::copy_file(app::to_path(png("jpeg_q92_420.jpg")), copy, std::filesystem::copy_options::overwrite_existing);
    w.open_media(app::from_path(copy));
    ASSERT_TRUE(wait_for([&] { return !w.frames().empty() && w.frames()[0] == copy && w.presented_index() == 0; }));
    QTest::qWait(200);
    EXPECT_EQ(log_text().count("Clean skies: checking"), 1);
    std::filesystem::remove(copy);
}
#endif

// ---- 24 Nov 2026: the app holds every shot's own codes (a still; a movie's frame through PNG), which BT.1886 reads as
// the video codes they are (core/source_curve.hpp); its masters carry it, through their JSON too ----
TEST(AppSource, TheAppsFramesAreReadAsTheirOwnCodes) {
    QSettings().clear();
    app::MainWindow w(false);
    EXPECT_TRUE(w.session().own_codes());
    EXPECT_TRUE(w.session().composite_params().own_codes);
    const MasterRequest q = w.master_request();
    EXPECT_TRUE(q.own_codes);
    const auto back = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(bool(back));
    EXPECT_TRUE(back->own_codes);
}

// ---- 1.5 (4 Dec 2026, Ahmed): the Log panel along the bottom; the Media panel's one Import, kind filter and sort ----
TEST(LogPanel, KeepsEveryLineWithItsLevelAndFolds) {
    QSettings().remove("ui/logPanelOpen");
    app::LogPanel p;
    EXPECT_FALSE(p.is_open());
    p.add("opened Porch.mp4: 97 frames at 24 fps");
    p.add("Porch.mov was not opened: no video stream");
    p.add("the model package is missing: C:/models/x");
    p.add("the model package is missing: C:/models/x");   // again at once: counted, not repeated
    p.add("Qt said so", app::LogPanel::Level::Warning, "qt");
    ASSERT_EQ(p.entries().size(), 4u);
    EXPECT_EQ(p.entries()[0].level, app::LogPanel::Level::Info);
    EXPECT_EQ(p.entries()[1].level, app::LogPanel::Level::Error);
    EXPECT_EQ(p.entries()[2].level, app::LogPanel::Level::Warning);
    EXPECT_EQ(p.entries()[2].repeats, 2);
    EXPECT_EQ(p.count(app::LogPanel::Level::Warning), 2);
    EXPECT_EQ(p.count(app::LogPanel::Level::Error), 1);
    EXPECT_EQ(p.last_line(), "Qt said so");
    EXPECT_TRUE(p.plain_text().startsWith("opened Porch.mp4"));
    EXPECT_EQ(p.findChild<QLabel*>("logErrorCount")->text(), QString::fromUtf8("\u2716 1"));
    p.set_open(true);
    EXPECT_TRUE(QSettings().value("ui/logPanelOpen").toBool());
    EXPECT_TRUE(p.findChild<QPlainTextEdit*>("logView")->toPlainText().contains("was not opened"));
    // Errors only: the one line.
    find<app::Seg>(p, "logFilter")->button("error")->click();   // Seg has no Q_OBJECT: findChild<app::Seg*> does not compile (Qt 6.8)
    const QString shown = p.findChild<QPlainTextEdit*>("logView")->toPlainText();
    EXPECT_TRUE(shown.contains("was not opened"));
    EXPECT_FALSE(shown.contains("opened Porch.mp4"));
    p.clear();
    EXPECT_TRUE(p.entries().empty());
    p.set_open(false);
    QSettings().remove("ui/logPanelOpen");
}

TEST(LogPanel, IsAlongTheBottomOfTheWindowAndCtrlLOpensIt) {
    QSettings().remove("ui/logPanelOpen");
    Window win("full");
    app::LogPanel* p = win.w.log_panel();
    ASSERT_NE(p, nullptr);
    win.w.log("a line from the window");
    EXPECT_EQ(p->last_line(), "a line from the window");
    // Under the body (viewer, rails), the whole width.
    const auto body = win.box(win.get("bodyStack")), log = win.box(p);
    EXPECT_GE(log[1], body[1] + body[3]);
    EXPECT_EQ(log[2], win.w.centralWidget()->width());
    QAction* a = win.w.findChild<QAction*>("showLog");
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a->shortcut(), QKeySequence("Ctrl+L"));
    a->trigger();
    EXPECT_TRUE(p->is_open());
    EXPECT_TRUE(win.shown(win.get("logView")));
    a->trigger();
    EXPECT_FALSE(p->is_open());
    QSettings().remove("ui/logPanelOpen");
}

TEST(Media, OneImportAKindFilterAndASort) {
    QSettings().remove("media/library");
    QSettings().remove("media/sort");
    Window win("full");
    auto* panel = win.w.media_panel();
    auto& lib = win.w.library();
    lib.clear();
    const auto dir = fresh_dir("media-kinds");
    std::filesystem::create_directories(dir / "seq");
    for (const char* f : {"seq/b_0001.exr", "seq/b_0002.exr", "a_photo.jpg", "z_clip.mov"}) std::ofstream(dir / f) << "x";
    auto q = [&](const char* f) { return QString::fromStdString((dir / f).string()); };
    // Import is one button, straight to the picker (no folder import, no dialog in front of it).
    auto* imp = win.w.findChild<QPushButton*>("mediaImport");
    ASSERT_NE(imp, nullptr);
    EXPECT_TRUE(imp->text().contains("Import"));
    EXPECT_EQ(win.w.findChild<QDialog*>("mediaImportDialog"), nullptr);
    // Sequences are detected by default: a frame brings its sequence in as one clip.
    EXPECT_TRUE(app::MediaPanel::detect_sequences());
    panel->imported({q("seq/b_0001.exr"), q("a_photo.jpg"), q("z_clip.mov")});
    ASSERT_EQ(panel->list()->count(), 3);
    EXPECT_NE(lib.find(q("seq")), nullptr);
    // The kind filter.
    panel->show_kind("movie");
    EXPECT_EQ(panel->list()->count(), 1);
    panel->show_kind("folder");
    EXPECT_EQ(panel->list()->count(), 1);
    EXPECT_EQ(text_of(win.w, "mediaBinCount"), "1 clip");
    panel->show_kind("all");
    // By name: a_photo, seq, z_clip.
    panel->set_sort("name");
    EXPECT_EQ(QFileInfo(panel->list()->item(0)->data(Qt::UserRole).toString()).fileName(), "a_photo.jpg");
    EXPECT_EQ(QFileInfo(panel->list()->item(2)->data(Qt::UserRole).toString()).fileName(), "z_clip.mov");
    panel->set_sort("newest");
    QSettings().remove("media/sort");
    QSettings().remove("media/library");
    std::filesystem::remove_all(dir);
}

// 1.5 row 45 (8 Dec 2026): Try curves. The link opens the strip and asks for it; a tile per curve, the one in use
// ticked; a click picks that curve; no frame says so.
TEST(AppSourceInspection, TryCurvesShowsEachCurveAndAClickPicksIt) {
    rudra::app::SourcePanel panel;
    std::vector<double> asked;
    panel.try_curves = [&](double ev) { asked.push_back(ev); };
    std::optional<rudra::SourceCurve> chosen;
    panel.picked = [&](rudra::SourceCurve c) { chosen = c; };
    panel.sync(rudra::SourceCurve::Bt1886Shoulder, {}, 0.f, {});
    auto* link = panel.findChild<QPushButton*>("sourceTryCurves");
    ASSERT_NE(link, nullptr);
    auto* strip = panel.findChild<QWidget*>("sourceCurveStrip");
    ASSERT_NE(strip, nullptr);
    EXPECT_TRUE(strip->isHidden());
    link->click();
    EXPECT_FALSE(strip->isHidden());
    ASSERT_EQ(asked.size(), 1u);
    EXPECT_EQ(asked.back(), -2.0);   // the highlights first, where the curves differ most
    EXPECT_TRUE(panel.curve_strip_open());

    rudra::SdrImage sdr(18, 32);
    for (int c = 0; c < 3; ++c)
        for (int y = 0; y < 18; ++y)
            for (int x = 0; x < 32; ++x) sdr.buffer().at(c, y, x) = float(x) / 31.f;
    const std::array<rudra::SourceCurve, 3> curves{rudra::SourceCurve::Bt1886Shoulder, rudra::SourceCurve::Hable,
                                                   rudra::SourceCurve::Agx};
    panel.set_curve_strip(rudra::curve_strip(sdr, rudra::FrameScalars{}, -1.0f, rudra::CompositeParams{}, curves, -2.0));
    auto* shoulder = panel.findChild<QToolButton*>("sourceCurveTile_bt1886_shoulder");
    auto* hable = panel.findChild<QToolButton*>("sourceCurveTile_hable");
    ASSERT_NE(shoulder, nullptr);
    ASSERT_NE(hable, nullptr);
    EXPECT_NE(panel.findChild<QToolButton*>("sourceCurveTile_agx"), nullptr);
    EXPECT_TRUE(shoulder->isChecked());
    EXPECT_FALSE(hable->isChecked());
    hable->click();
    ASSERT_TRUE(chosen.has_value());
    EXPECT_EQ(*chosen, rudra::SourceCurve::Hable);
    panel.sync(rudra::SourceCurve::Hable, {}, 0.f, {});
    EXPECT_TRUE(hable->isChecked());
    EXPECT_FALSE(shoulder->isChecked());

    panel.findChild<QPushButton*>("sourceCurveStripEvZero")->click();
    ASSERT_EQ(asked.size(), 2u);
    EXPECT_EQ(asked.back(), 0.0);
    EXPECT_EQ(panel.curve_strip_ev(), 0.0);

    panel.set_curve_strip({});
    EXPECT_TRUE(panel.findChild<QLabel*>("sourceCurveStripNote")->text().startsWith("Open a shot"));
    link->click();
    EXPECT_TRUE(strip->isHidden());
    EXPECT_FALSE(panel.curve_strip_open());
}

// The Source report as rows, with the whole of it under Details (UI review: it was one wall of text).
TEST(AppSourceInspection, TheReportIsRowsWithTheRestUnderDetails) {
    QSettings().remove("ui/sourceDetails");
    rudra::app::SourcePanel panel;
    rudra::VideoStreamInfo stream;
    stream.width = 1920;
    stream.height = 1080;
    stream.color_range = "tv";
    stream.color_transfer = "bt709";
    panel.inspect_source(true, true, stream);
    EXPECT_FALSE(panel.findChild<QWidget*>("sourceSummary")->isHidden());
    EXPECT_TRUE(panel.findChild<QLabel*>("sourceInspection")->isHidden());   // folded under Details
    EXPECT_EQ(panel.findChild<QLabel*>("sourceSuggest")->text(), "Suggested: BT.1886 shoulder");
    EXPECT_TRUE(panel.findChild<QLabel*>("sourceFlag")->text().startsWith("Limited range"));
    panel.findChild<QPushButton*>("sourceDetailsBtn")->click();
    EXPECT_FALSE(panel.findChild<QLabel*>("sourceInspection")->isHidden());
    panel.findChild<QPushButton*>("sourceDetailsBtn")->click();
    // 6 Dec 2026: the suggestion under the Curve menu, with Use while another curve is on screen
    std::optional<rudra::SourceCurve> chosen;
    panel.picked = [&](rudra::SourceCurve c) { chosen = c; };
    panel.sync(rudra::SourceCurve::Aces, {}, 0.f, {});
    auto* use = panel.findChild<QPushButton*>("sourceSuggestUse");
    ASSERT_NE(use, nullptr);
    EXPECT_FALSE(use->isHidden());
    use->click();
    ASSERT_TRUE(chosen.has_value());
    EXPECT_EQ(*chosen, rudra::SourceCurve::Bt1886Shoulder);
    panel.sync(rudra::SourceCurve::Bt1886Shoulder, {}, 0.f, {});
    EXPECT_TRUE(use->isHidden());
    EXPECT_FALSE(panel.findChild<QLabel*>("sourceSuggestOk")->isHidden());
    EXPECT_EQ(panel.findChild<QPushButton*>("sourceDetailsBtn")->text(), QStringLiteral("File report \u25b8"));
    // a file with no colour tags says so (it read "— · —")
    stream.color_transfer.reset();
    stream.color_primaries = "unknown";
    panel.inspect_source(true, true, stream);
    bool untagged = false;
    for (auto* l : panel.findChildren<QLabel*>()) untagged = untagged || l->text() == "Not tagged";
    EXPECT_TRUE(untagged);
    panel.inspect_source(false, false, {});   // no shot: the one line, whole
    EXPECT_TRUE(panel.findChild<QWidget*>("sourceSummary")->isHidden());
    EXPECT_FALSE(panel.findChild<QLabel*>("sourceInspection")->isHidden());
    QSettings().remove("ui/sourceDetails");
}

// 1.5 (4 Dec 2026, Ahmed: "do the missing parts"): the bin's metadata table, nested bins, relink, colours, flags,
// names, keys, progress and the Clip info inspector.
TEST(Media, BinsNestRenameMoveAndDeleteWithWhatIsInside) {
    app::MediaLibrary lib;
    const QString day = lib.create_bin("Day 2");
    const QString plates = lib.create_bin("Plates", day);
    EXPECT_EQ(plates, "Day 2/Plates");
    EXPECT_EQ(app::MediaLibrary::bin_leaf(plates), "Plates");
    EXPECT_EQ(app::MediaLibrary::bin_parent(plates), "Day 2");
    EXPECT_EQ(lib.create_bin("a/b"), "a-b");   // '/' is the nesting, not part of a name
    lib.add("/x/a.mov");
    lib.file("/x/a.mov", plates);
    EXPECT_EQ(lib.bins_in_order(), (QStringList{"a-b", "Day 2", "Day 2/Plates"}));
    // Renaming the parent carries the bins inside it and their clips.
    EXPECT_TRUE(lib.rename_bin(day, "Day 3"));
    EXPECT_TRUE(lib.bins().contains("Day 3/Plates"));
    EXPECT_EQ(lib.count("Day 3/Plates"), 1);
    EXPECT_TRUE(lib.rename_bin("Day 3/Plates", "BG"));   // a leaf name keeps it where it is
    EXPECT_TRUE(lib.bins().contains("Day 3/BG"));
    EXPECT_TRUE(lib.move_bin("Day 3/BG", {}));
    EXPECT_TRUE(lib.bins().contains("BG"));
    EXPECT_FALSE(lib.move_bin("Day 3", "Day 3"));
    EXPECT_TRUE(lib.move_bin("BG", "Day 3"));
    EXPECT_TRUE(lib.delete_bin("Day 3"));   // and what is inside it; the clip stays in All media
    EXPECT_EQ(lib.bins(), QStringList{"a-b"});
    EXPECT_EQ(lib.clips().size(), 1u);
    EXPECT_TRUE(lib.clips().front().bins.isEmpty());
}

TEST(Media, ARelinkedClipKeepsItsBinsColourAndSettings) {
    const auto dir = fresh_dir("media-relink");
    std::filesystem::create_directories(dir / "old");
    std::filesystem::create_directories(dir / "new/deep");
    std::ofstream(dir / "new/deep/A001.mov") << "x";
    const QString was = QString::fromStdString((dir / "old/A001.mov").string());
    app::MediaLibrary lib;
    lib.add(was);
    const QString bin = lib.create_bin("Selects");
    lib.file(was, bin);
    lib.find(was)->colour = "green";
    lib.find(was)->flag = "good";
    lib.find(was)->add_version(QJsonObject{{"exposure", 0.5}});
    EXPECT_TRUE(lib.find(was)->offline());
    const QString now = QString::fromStdString((dir / "new/deep/A001.mov").string());
    EXPECT_FALSE(lib.relink(was, "/nowhere/A001.mov"));   // not there
    ASSERT_TRUE(lib.relink(was, now));
    const app::MediaClip* c = lib.find(now);
    ASSERT_NE(c, nullptr);
    EXPECT_FALSE(c->offline());
    EXPECT_TRUE(c->bins.contains(bin));
    EXPECT_EQ(c->colour, "green");
    EXPECT_EQ(c->flag, "good");
    EXPECT_TRUE(c->has_settings());
    EXPECT_FALSE(c->scanned());   // looked at again where it is now
    // Through the window: every offline clip found by name in a folder.
    QSettings().remove("media/library");
    Window win("full");
    auto& wl = win.w.library();
    wl.clear();
    wl.add(was);
    EXPECT_EQ(win.w.relink_offline_in(QString::fromStdString((dir / "new").string())), 1);
    EXPECT_NE(wl.find(now), nullptr);
    QSettings().remove("media/library");
    // 12 Dec 2026: the window's look at the clip can still hold it on Windows, and remove_all then threw ("being used
    // by another process") after every check had passed. The next run's fresh_dir clears what is left.
    std::error_code left;
    std::filesystem::remove_all(dir, left);
}

TEST(Media, TheListIsATableOfColumnsAndTheInspectorSaysWhatAClipIs) {
    QSettings().remove("media/library");
    QSettings().remove("media/columns");
    Window win("full");
    auto* panel = win.w.media_panel();
    auto& lib = win.w.library();
    lib.clear();
    const auto dir = fresh_dir("media-table");
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "b.mov") << "x";
    std::ofstream(dir / "a.jpg") << "x";
    const QString mov = QString::fromStdString((dir / "b.mov").string()), jpg = QString::fromStdString((dir / "a.jpg").string());
    lib.add(jpg);
    app::MediaClip* m = lib.add(mov);
    m->length = "0:04";
    m->meta = QJsonObject{{"fps", 23.976}, {"frames", 96}, {"seconds", 4.004}, {"width", 1920}, {"height", 1080},
                          {"codec", "ProRes 422 HQ"}, {"bits", 10}, {"chroma", "4:2:2"}, {"primaries", "bt709"},
                          {"transfer", "bt709"}, {"timecode", "01:00:10:00"}, {"reel", "A001"}};
    panel->set_list_mode(true);
    EXPECT_EQ(panel->list()->viewMode(), QListView::ListMode);
    app::ClipTable* t = panel->table();
    ASSERT_NE(t, nullptr);
    EXPECT_FALSE(t->isHidden());
    ASSERT_EQ(t->topLevelItemCount(), 2);
    QTreeWidgetItem* row = nullptr;
    for (int i = 0; i < 2; ++i)
        if (t->topLevelItem(i)->data(0, Qt::UserRole).toString() == app::MediaLibrary::clean(mov)) row = t->topLevelItem(i);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->text(t->column("fps")), "23.976");
    EXPECT_EQ(row->text(t->column("resolution")), QString::fromUtf8("1920 × 1080"));
    EXPECT_EQ(row->text(t->column("codec")), "ProRes 422 HQ");
    EXPECT_EQ(row->text(t->column("timecode")), "01:00:10:00");
    EXPECT_EQ(row->text(t->column("bits")), "10-bit 4:2:2");
    EXPECT_TRUE(t->isColumnHidden(t->column("path")));   // off by default; the header's menu shows it
    // Sorting by a column.
    t->sortByColumn(t->column("name"), Qt::AscendingOrder);
    EXPECT_EQ(t->topLevelItem(0)->text(0), "a.jpg");
    // Search finds a reel.
    win.w.findChild<QLineEdit*>("mediaSearch")->setText("A001");
    EXPECT_EQ(t->topLevelItemCount(), 1);
    win.w.findChild<QLineEdit*>("mediaSearch")->clear();
    // The inspector, for the selected clip.
    panel->show_info(true);
    panel->select({mov});
    EXPECT_EQ(panel->inspected(), app::MediaLibrary::clean(mov));
    bool reel = false;
    for (QLabel* l : win.w.findChild<QWidget*>("mediaInspector")->findChildren<QLabel*>()) reel = reel || l->text() == "A001";
    EXPECT_TRUE(reel);
    panel->show_info(false);
    panel->set_list_mode(false);
    QSettings().remove("media/library");
    QSettings().remove("media/infoOpen");
    QSettings().remove("media/listMode");
    std::filesystem::remove_all(dir);
}

TEST(Media, ColoursFlagsNamesKeysAndProgress) {
    QSettings().remove("media/library");
    Window win("full");
    auto* panel = win.w.media_panel();
    auto& lib = win.w.library();
    lib.clear();
    const auto dir = fresh_dir("media-triage");
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "a.mov") << "x";
    std::ofstream(dir / "b.mov") << "x";
    const QString a = QString::fromStdString((dir / "a.mov").string()), b = QString::fromStdString((dir / "b.mov").string());
    lib.add(a);
    lib.add(b);
    panel->refresh();
    panel->set_colour({a, b}, "red");
    panel->set_flag({a}, "good");
    EXPECT_EQ(lib.find(a)->colour, "red");
    EXPECT_EQ(lib.find(a)->flag, "good");
    EXPECT_TRUE(app::clip_colour("red").isValid());
    EXPECT_FALSE(app::clip_colour("").isValid());
    EXPECT_TRUE(panel->rename_clip(a, "SH010 hero"));
    EXPECT_EQ(lib.find(a)->name(), "SH010 hero");
    EXPECT_EQ(lib.find(a)->file_name(), "a.mov");
    EXPECT_TRUE(panel->rename_clip(a, "a.mov"));   // the file's own name: no label
    EXPECT_TRUE(lib.find(a)->label.isEmpty());
    // Saved with the library.
    app::MediaLibrary back;
    back.from_json(lib.to_json());
    EXPECT_EQ(back.find(b)->colour, "red");
    // Enter opens the selection.
    QStringList opened;
    auto was_open = panel->open;
    panel->open = [&opened](const QStringList& p) { opened = p; };
    panel->select({b});
    QTest::keyClick(panel->list(), Qt::Key_Return);
    EXPECT_EQ(opened, QStringList{app::MediaLibrary::clean(b)});
    panel->open = was_open;
    EXPECT_EQ(panel->remove_clips({b}), 1);
    EXPECT_EQ(lib.clips().size(), 1u);
    EXPECT_TRUE(std::filesystem::exists(dir / "b.mov"));   // the files stay
    // The import's progress row.
    panel->set_progress(1, 4);
    EXPECT_TRUE(win.shown(win.get("mediaProgress")));
    EXPECT_EQ(text_of(win.w, "mediaProgressText"), "Analysing 2 of 4");
    panel->set_progress(4, 4);
    EXPECT_FALSE(win.shown(win.get("mediaProgress")));
    QSettings().remove("media/library");
    std::filesystem::remove_all(dir);
}

#ifdef RUDRA_HAVE_STILL_DECODE
// The scan reads a movie's facts and keeps frames to scrub through.
TEST(Media, TheScanReadsTheMoviesFactsAndKeepsFramesToScrub) {
    const auto dir = fresh_dir("media-probe");
    std::filesystem::create_directories(dir);
    const auto movie = dir / "bars.mov";
    const auto made = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=size=320x180:rate=24:duration=2",
                                          "-c:v", "libx264", "-pix_fmt", "yuv420p", "-timecode", "01:00:00:00", "-color_primaries",
                                          "bt709", "-color_trc", "bt709", "-colorspace", "bt709", movie.string()});
    if (!made || made->exit_code != 0) GTEST_SKIP() << "no ffmpeg";
    const app::MediaScan s = app::scan_media_file(QString::fromStdString(movie.string()));
    ASSERT_TRUE(s.ok) << s.error.toStdString();
    EXPECT_EQ(s.meta.value("fps").toDouble(), 24.0);
    EXPECT_EQ(s.meta.value("frames").toInt(), 48);
    EXPECT_TRUE(s.meta.value("codec").toString().startsWith("H.264")) << s.meta.value("codec").toString().toStdString();
    EXPECT_EQ(s.meta.value("bits").toInt(), 8);
    EXPECT_EQ(s.meta.value("timecode").toString(), "01:00:00:00");
    EXPECT_EQ(s.meta.value("width").toInt(), 320);
    EXPECT_GE(s.strip.size(), 6u);
    std::filesystem::remove_all(dir);
}
#endif

TEST(Media, HoverScrubsThroughAClipsFrames) {
    QSettings().remove("media/library");
    Window win("full");
    auto* panel = win.w.media_panel();
    auto& lib = win.w.library();
    lib.clear();
    const auto dir = fresh_dir("media-hover");
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "c.mov") << "x";
    const QString c = QString::fromStdString((dir / "c.mov").string());
    lib.add(c);
    panel->set_sidebar(false);   // the hover scrub is the full panel's; 1.5 final opens on the sidebar
    panel->set_list_mode(false);
    std::vector<QImage> frames;
    for (int i = 0; i < 8; ++i) {
        QImage f(64, 36, QImage::Format_RGB32);
        f.fill(QColor(i * 30, 40, 200 - i * 20));
        frames.push_back(f);
    }
    panel->set_strip(c, frames);
    EXPECT_EQ(panel->strip(c).size(), 8u);
    panel->refresh();
    ASSERT_EQ(panel->list()->count(), 1);
    QListWidgetItem* it = panel->list()->item(0);
    const QRect r = panel->list()->visualItemRect(it);
    const QSize is = panel->list()->iconSize();
    auto mid = [&](QListWidgetItem* x) { const QImage im = x->icon().pixmap(is).toImage(); return qint64(im.pixel(im.width() / 3, im.height() / 2)); };
    const qint64 before = mid(it);
    QMouseEvent move(QEvent::MouseMove, QPointF(r.left() + r.width() * 0.9, r.top() + 10), QPointF(), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(panel->list()->viewport(), &move);
    const qint64 after = mid(panel->list()->item(0));
    EXPECT_NE(before, after);   // a frame from late in the clip
    QSettings().remove("media/library");
    std::filesystem::remove_all(dir);
}

// ---- 1.5 (4 Dec 2026, Ahmed: "users raise the exposure and the compression shows in the shadows"): the shadow clean ----
TEST(CleanCompression, TheShadowCleansStrengthComesFromHowHardTheCodecStarvedThePicture) {
    using app::ShadowClean;
    // A 10-bit HEVC master at 15 Mbps (1080p24, ~0.30 bits a pixel): its shadows are its own.
    EXPECT_EQ(app::choose_shadow_clean(false, "hevc", 0.30, 10, 1.00, 1.00), ShadowClean::Off);
    // Web H.264 (x264 CRF 28, 0.016-0.030 measured) and an 8-bit 1440p H.264 at 4.5 Mbps (0.050): standard.
    EXPECT_EQ(app::choose_shadow_clean(false, "h264", 0.016, 8, 1.09, 1.05), ShadowClean::Standard);
    EXPECT_EQ(app::choose_shadow_clean(false, "h264", 0.030, 8, 1.09, 1.05), ShadowClean::Standard);
    EXPECT_EQ(app::choose_shadow_clean(false, "h264", 0.051, 8, 1.08, 1.03), ShadowClean::Standard);
    // x265 CRF 30 (0.008-0.018 measured): standard, and strong when starved harder.
    EXPECT_EQ(app::choose_shadow_clean(false, "hevc", 0.018, 8, 1.03, 1.03), ShadowClean::Standard);
    EXPECT_EQ(app::choose_shadow_clean(false, "hevc", 0.005, 8, 1.03, 1.03), ShadowClean::Strong);
    // A good H.264 (~0.12): light; its lifted shadows' block grid raises it a step.
    EXPECT_EQ(app::choose_shadow_clean(false, "h264", 0.12, 8, 1.02, 1.00), ShadowClean::Light);
    EXPECT_EQ(app::choose_shadow_clean(false, "h264", 0.12, 8, 1.02, 1.20), ShadowClean::Standard);
    // A ProRes is judged by what it shows (it may have been made from an H.264).
    EXPECT_EQ(app::choose_shadow_clean(false, "prores", 1.5, 10, 1.00, 1.00), ShadowClean::Off);
    EXPECT_EQ(app::choose_shadow_clean(false, "prores", 1.5, 10, 1.00, 1.10), ShadowClean::Light);
    // A JPEG by its block grid.
    EXPECT_EQ(app::choose_shadow_clean(true, {}, 0, 8, 1.02, 1.0), ShadowClean::Off);
    EXPECT_EQ(app::choose_shadow_clean(true, {}, 0, 8, 1.20, 1.0), ShadowClean::Standard);
    EXPECT_EQ(app::choose_shadow_clean(true, {}, 0, 8, 1.40, 1.0), ShadowClean::Strong);
    EXPECT_EQ(app::parse_shadow_clean("Standard"), ShadowClean::Standard);
    EXPECT_FALSE(app::parse_shadow_clean("auto"));
}

TEST(CleanCompression, TheShadowGridSeesBlocksTheWholeFrameMisses) {
    const int w = 256, h = 128;
    std::vector<std::uint8_t> smooth(std::size_t(w) * h), blocky(std::size_t(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            // A dark ramp (codes 20..60) with fine noise; the blocky one holds each 8x8 block's mean.
            const double v = 20.0 + 40.0 * x / (w - 1) + ((x * 7 + y * 13) % 5 - 2) * 0.6;
            smooth[std::size_t(y) * w + x] = std::uint8_t(std::lround(v));
        }
    for (int by = 0; by < h; by += 8)
        for (int bx = 0; bx < w; bx += 8) {
            double s = 0;
            for (int y = by; y < by + 8; ++y)
                for (int x = bx; x < bx + 8; ++x) s += smooth[std::size_t(y) * w + x];
            for (int y = by; y < by + 8; ++y)
                for (int x = bx; x < bx + 8; ++x) blocky[std::size_t(y) * w + x] = std::uint8_t(std::lround(s / 64));
        }
    EXPECT_LT(app::shadow_block_grid(smooth.data(), w, h, w), 1.1);
    EXPECT_GT(app::shadow_block_grid(blocky.data(), w, h, w), 1.5);
    // Bright pictures have no shadows to judge: 1.0.
    std::vector<std::uint8_t> bright(std::size_t(w) * h, 200);
    EXPECT_DOUBLE_EQ(app::shadow_block_grid(bright.data(), w, h, w), 1.0);
}

TEST(CleanCompression, TheShadowCleanWritesTenBitsAndTakesTheLiftedBlocksAway) {
    const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    if (ffmpeg.isEmpty()) GTEST_SKIP() << "no ffmpeg";
    const auto dir = fresh_dir("shadow-clean");
    std::filesystem::create_directories(dir);
    const QString src = QString::fromStdString((dir / "dark.mp4").string()), out = QString::fromStdString((dir / "clean.mkv").string());
    // A dark, slightly noisy, moving ramp squeezed by x264: blocks and plateaus in the shadows.
    QProcess make;
    make.start(ffmpeg, {"-v", "error", "-y", "-f", "lavfi", "-i",
                        "gradients=s=320x192:c0=0x060606:c1=0x262626:x0=0:y0=0:x1=320:y1=192:speed=0.02:d=1:r=24,noise=alls=1:allf=t",
                        "-c:v", "libx264", "-crf", "36", "-pix_fmt", "yuv420p", src});
    ASSERT_TRUE(make.waitForFinished(60000));
    if (make.exitCode() != 0) GTEST_SKIP() << make.readAllStandardError().toStdString();
    const QStringList args = app::clean_movie_arguments(src, out, 0, app::ShadowClean::Standard, "yuv420p");
    EXPECT_TRUE(args.contains("-filter_complex"));
    if (qEnvironmentVariableIsSet("RUDRA_PRINT_GRAPH")) std::cout << "GRAPH " << args[args.indexOf("-filter_complex") + 1].toStdString() << std::endl;
    QProcess clean;
    clean.start(ffmpeg, args);
    ASSERT_TRUE(clean.waitForFinished(120000));
    if (clean.exitCode() != 0 && QString::fromUtf8(clean.readAllStandardError()).contains("No such filter"))
        GTEST_SKIP() << "this ffmpeg has no limitdiff or bilateral";
    ASSERT_EQ(clean.exitCode(), 0) << clean.readAllStandardError().toStdString();
    QProcess probe;
    probe.start(QStandardPaths::findExecutable("ffprobe"), {"-v", "error", "-select_streams", "v:0", "-show_entries",
                                                           "stream=pix_fmt,color_range", "-of", "default=nw=1", out});
    ASSERT_TRUE(probe.waitForFinished(30000));
    EXPECT_TRUE(QString::fromUtf8(probe.readAllStandardOutput()).contains("pix_fmt=yuv420p10le"));
    // The lifted shadows' block grid, before and after (the same middle frame as 8-bit luma).
    auto grid = [&](const QString& f) {
        QProcess p;
        p.start(ffmpeg, {"-v", "error", "-ss", "0.5", "-i", f, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "gray", "-"});
        p.waitForFinished(30000);
        const QByteArray raw = p.readAllStandardOutput();
        return raw.size() >= 320 * 192 ? app::shadow_block_grid(reinterpret_cast<const std::uint8_t*>(raw.constData()), 320, 192, 320) : -1.0;
    };
    const double before = grid(src), after = grid(out);
    EXPECT_GT(before, 0.0);
    EXPECT_LT(after, before);
    EXPECT_GT(before, 1.25);   // the blocks a +3 stop lift shows (1.39 to 1.85 between runs: the encoder threads)
    EXPECT_LT(after, 1.12) << before << " -> " << after;   // gone (1.05)
    std::filesystem::remove_all(dir);
}

// ---- 5 Dec 2026 (Ahmed: "remove full compression"): the motion clean between two ffmpegs ----
TEST(CleanCompression, TheMotionCleanIsForLossyMoviesAndKeepsTheSourcesSoundTagsAndRate) {
    EXPECT_TRUE(app::motion_clean_applies("h264", "yuv420p"));
    EXPECT_TRUE(app::motion_clean_applies("hevc", "yuv420p10le"));
    EXPECT_TRUE(app::motion_clean_applies("mpeg2video", "yuv422p"));
    EXPECT_FALSE(app::motion_clean_applies("prores", "yuv422p10le"));   // a mezzanine codec: the spatial clean only
    EXPECT_FALSE(app::motion_clean_applies("ffv1", "yuv420p10le"));
    EXPECT_FALSE(app::motion_clean_applies("h264", "yuv444p"));         // not what the raw pipe is sized for
    EXPECT_FALSE(app::motion_clean_applies("h264", "rgb24"));
    EXPECT_FLOAT_EQ(app::motion_clean_sigma(app::ShadowClean::Standard), 3.0f);
    const QStringList d = app::clean_decode_arguments("in.mp4", 4, "420");
    EXPECT_EQ(d.value(d.indexOf("-vf") + 1), "spp=quality=3:qp=4,format=yuv420p16le");
    EXPECT_EQ(d.value(d.indexOf("-pix_fmt") + 1), "yuv420p16le");
    EXPECT_EQ(d.value(d.indexOf("-fps_mode") + 1), "passthrough");   // every frame once
    EXPECT_EQ(d.last(), "-");
    EXPECT_EQ(app::clean_decode_arguments("in.mp4", 0, "422").value(d.indexOf("-vf") + 1), "format=yuv422p16le");
    const QStringList e = app::clean_encode_arguments("in.mp4", "out.mkv", 1920, 1080, "24000/1001", app::ShadowClean::Standard,
                                                      "420", {"-color_primaries", "bt709"});
    EXPECT_EQ(e.value(e.indexOf("-s") + 1), "1920x1080");
    EXPECT_EQ(e.value(e.indexOf("-r") + 1), "24000/1001");
    EXPECT_TRUE(e.contains("1:a?"));                           // the source's sound
    EXPECT_EQ(e.value(e.indexOf("-map_metadata") + 1), "1");  // and its timecode
    EXPECT_EQ(e.value(e.indexOf("-color_primaries") + 1), "bt709");
    EXPECT_LT(e.indexOf("-color_primaries"), e.indexOf("-i"));
    EXPECT_GT(e.lastIndexOf("-color_primaries"), e.lastIndexOf("-i"));
    EXPECT_EQ(e.value(e.indexOf("-c:v") + 1), "ffv1");
    EXPECT_TRUE(e.value(e.indexOf("-filter_complex") + 1).contains("yuv420p10le"));   // 10 bits, the shadow clean after it
    EXPECT_EQ(e.last(), "out.mkv");
    // Its own cache folder: a copy made without it is not taken for one made with it.
    EXPECT_NE(app::clean_cache_dir("D:/video/01V.mp4", 0, app::ShadowClean::Standard, true),
              app::clean_cache_dir("D:/video/01V.mp4", 0, app::ShadowClean::Standard, false));
}

TEST(CleanCompression, TimedHdMovie) {
    const auto src=qEnvironmentVariable("RUDRA_BENCH_HD");
    if (src.isEmpty()) GTEST_SKIP();
    const auto ffmpeg=QStandardPaths::findExecutable("ffmpeg");
    ASSERT_FALSE(ffmpeg.isEmpty());
    const auto dir=fresh_dir("clean-bench");
    std::filesystem::create_directories(dir);
    auto out=QString::fromStdString((dir/"clean.mkv").string());
    int seen=0;
    QElapsedTimer t;
    t.start();
    const auto err=app::run_motion_clean(ffmpeg,app::clean_decode_arguments(src,2,"420"),
        app::clean_encode_arguments(src,out,1920,1080,"60000/1001",app::ShadowClean::Standard,"420",{}),
        1920,1080,"420",3.f,QString::fromStdString(dir.string()),[&](int n){seen=n;return true;});
    const auto ms=t.elapsed();
    ASSERT_TRUE(err.isEmpty())<<err.toStdString();
    EXPECT_EQ(seen,16);
    QProcess hash;
    hash.start(ffmpeg,{"-v","error","-i",out,"-map","0:v:0","-f","hash","-"});
    ASSERT_TRUE(hash.waitForFinished(60000));
    ASSERT_EQ(hash.exitCode(),0);
    std::cout << "HD_CLEAN " << ms << " ms " << hash.readAllStandardOutput().toStdString() << std::endl;
    std::filesystem::remove_all(dir);
}

TEST(CleanCompression, TheMotionCleanMakesATenBitCopyWithEveryFrame) {
    const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    if (ffmpeg.isEmpty()) GTEST_SKIP() << "no ffmpeg";
    const auto dir = fresh_dir("motion-clean");
    std::filesystem::create_directories(dir);
    const QString src = QString::fromStdString((dir / "web.mp4").string()), out = QString::fromStdString((dir / "clean.mkv").string());
    QProcess make;   // a moving, noisy picture squeezed by x264, with sound
    make.start(ffmpeg, {"-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=320x192:d=1:r=24,noise=alls=12:allf=t", "-f", "lavfi",
                        "-i", "sine=d=1", "-c:v", "libx264", "-crf", "32", "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", src});
    ASSERT_TRUE(make.waitForFinished(60000));
    if (make.exitCode() != 0) GTEST_SKIP() << make.readAllStandardError().toStdString();
    int seen = 0;
    const QString err = app::run_motion_clean(ffmpeg, app::clean_decode_arguments(src, 0, "420"),
                                              app::clean_encode_arguments(src, out, 320, 192, "24/1", app::ShadowClean::Off, "420", {}),
                                              320, 192, "420", 3.0f, QString::fromStdString(dir.string()), [&](int f) { seen = f; return true; });
    ASSERT_TRUE(err.isEmpty()) << err.toStdString();
    EXPECT_EQ(seen, 24);
    QProcess probe;
    probe.start(QStandardPaths::findExecutable("ffprobe"), {"-v", "error", "-count_frames", "-show_entries",
                                                           "stream=codec_type,pix_fmt,nb_read_frames", "-of", "default=nw=1", out});
    ASSERT_TRUE(probe.waitForFinished(30000));
    const QString info = QString::fromUtf8(probe.readAllStandardOutput());
    EXPECT_TRUE(info.contains("pix_fmt=yuv420p10le")) << info.toStdString();
    EXPECT_TRUE(info.contains("nb_read_frames=24")) << info.toStdString();
    EXPECT_TRUE(info.contains("codec_type=audio")) << info.toStdString();
    // Stopped by its caller: it says so, and leaves nothing running.
    EXPECT_EQ(app::run_motion_clean(ffmpeg, app::clean_decode_arguments(src, 0, "420"),
                                    app::clean_encode_arguments(src, out, 320, 192, "24/1", app::ShadowClean::Off, "420", {}),
                                    320, 192, "420", 3.0f, QString::fromStdString(dir.string()), [](int f) { return f < 5; }),
              "stopped");
    // Stopped after its first frame, with the shadow clean: ffmpeg 6.1.1 does not end by itself there.
    const auto t0 = std::chrono::steady_clock::now();
    EXPECT_EQ(app::run_motion_clean(ffmpeg, app::clean_decode_arguments(src, 0, "420"),
                                    app::clean_encode_arguments(src, out, 320, 192, "24/1", app::ShadowClean::Standard, "420", {}),
                                    320, 192, "420", 3.0f, QString::fromStdString(dir.string()), [](int) { return false; }),
              "stopped");
    EXPECT_LT(std::chrono::steady_clock::now() - t0, std::chrono::seconds(20));
    std::filesystem::remove_all(dir);
}

// 5 Dec 2026: a running clean can be stopped; the shot stays the original and no copy is left to be taken for one.
TEST(CleanCompression, AStopLeavesTheOriginalAndNoCopy) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode";   // the movie opens through it (open_source)
#else
    const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    if (ffmpeg.isEmpty()) GTEST_SKIP() << "no ffmpeg";
    QSettings().clear();
    QSettings().setValue("clean/shadows", "standard");   // by hand: the clean runs whatever the bitrate
    const auto dir = fresh_dir("clean-stop");
    std::filesystem::create_directories(dir);
    const QString src = QString::fromStdString((dir / "web.mp4").string());
    QProcess make;
    make.start(ffmpeg, {"-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=320x192:d=8:r=24,noise=alls=10:allf=t",
                        "-c:v", "libx264", "-crf", "30", "-pix_fmt", "yuv420p", src});
    ASSERT_TRUE(make.waitForFinished(60000));
    if (make.exitCode() != 0) GTEST_SKIP() << make.readAllStandardError().toStdString();
    Window win("full");
    auto& w = win.w;
    w.open_media(src);
    ASSERT_TRUE(wait_for([&] { return w.frame_sdr() != nullptr; }, 20000));
    auto* btn = w.findChild<QPushButton*>("sourceCheckCompression");
    auto* line = w.findChild<QLabel*>("sourceCompressionStatus");
    ASSERT_NE(btn, nullptr);
    w.clean_compression();   // measures off the window's thread, then cleans
    ASSERT_TRUE(wait_for([&] { return w.cleaning_compression(); }, 60000));
    EXPECT_EQ(btn->text(), "Stop");
    EXPECT_TRUE(btn->isEnabled());
    btn->click();
    EXPECT_FALSE(w.cleaning_compression());
    EXPECT_EQ(btn->text(), "Check");
    EXPECT_TRUE(line->text().startsWith("Stopped")) << line->text().toStdString();
    QTest::qWait(3500);   // the worker's ffmpeg lets go of the unfinished copy
    EXPECT_FALSE(w.shot_clean_sidecar().has_value());
    for (int qp : app::kCleanQps) {
        const QDir cache(app::clean_cache_dir(src, qp, app::ShadowClean::Standard, true));
        EXPECT_TRUE(cache.entryList({"run-*"}, QDir::Dirs | QDir::NoDotAndDotDot).isEmpty()) << cache.path().toStdString();
    }
    QSettings().clear();
#endif
}

// 5 Dec 2026: the pixel check's card stops a running clean, and offers the motion clean (clean/motion).
TEST(CleanCompression, TheChecksCardStopsACleanAndOffersTheMotionClean) {
    QSettings().clear();
    app::PixelScanView scan;
    scan.resize(1400, 900);
    QImage frame(256, 160, QImage::Format_RGB888);
    frame.fill(QColor(20, 20, 20));
    int stops = 0;
    scan.stop_requested = [&] { ++stops; };
    scan.start(frame, "test", 0.0);
    auto* motion = scan.findChild<QCheckBox*>("scanMotionClean");
    ASSERT_NE(motion, nullptr);
    EXPECT_TRUE(motion->isChecked());   // on unless turned off
    motion->setChecked(false);
    EXPECT_EQ(QSettings().value("clean/motion").toString(), "off");
    motion->setChecked(true);
    EXPECT_EQ(QSettings().value("clean/motion").toString(), "auto");
    scan.set_cleaning(true);
    auto* go = scan.findChild<QPushButton*>("scanGo");
    ASSERT_NE(go, nullptr);
    EXPECT_EQ(go->text(), "Stop cleaning");
    EXPECT_TRUE(go->isEnabled());
    go->click();
    EXPECT_EQ(stops, 1);
    QSettings().clear();
}

// The whole action on a real shot (RUDRA_HARD_CLIP: an 8-bit web H.264 with dark shadows): Check compression finds the
// shadows, picks a strength, and the shot becomes a 10-bit cleaned copy whose sidecar says what was done.
#ifdef RUDRA_HAVE_STILL_DECODE
TEST(CleanCompression, AWebMovieIsCleanedInTheShadowsEndToEnd) {
    const QString clip = qEnvironmentVariable("RUDRA_HARD_CLIP");
    if (clip.isEmpty() || QStandardPaths::findExecutable("ffmpeg").isEmpty()) GTEST_SKIP() << "set RUDRA_HARD_CLIP";
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    w.open_media(clip);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }, 60000));
    w.clean_compression();
    // A clean input has a terminal result too. Report a wrong fixture immediately.
    ASSERT_TRUE(wait_for([&] {
        return w.shot_clean_sidecar().has_value() ||
               w.log_panel()->plain_text().contains(QStringLiteral("Clean compression: no block grid to clean"));
    }, 600000)) << w.log_panel()->plain_text().toStdString();
    const auto side = w.shot_clean_sidecar();
    ASSERT_TRUE(side.has_value()) << w.log_panel()->plain_text().toStdString();
    std::cout << "sidecar: " << side->filter.toStdString() << " | " << app::shadow_clean_id(side->shadows).toStdString() << " | "
              << side->shadows_why.toStdString() << " | shadow grid before " << side->shadow_grid_before << std::endl;
    if (side->motion_radius > 0) {
        EXPECT_EQ(side->qp, 0);
        EXPECT_EQ(side->shadows, app::ShadowClean::Off);
    } else {
        EXPECT_NE(side->shadows, app::ShadowClean::Off);
    }
}

// Exercise the application action rather than only the FFmpeg command builder.
static void check_clean_movie(const QString& clip, const QString& expected) {
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    w.open_media(clip);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }, 60000));
    ASSERT_TRUE(w.shot_video() && w.shot_video()->stream);
    const auto times = w.shot_video()->frame_times;
    const auto input = *w.shot_video()->stream;
    const auto source = w.shot_video()->path;
    w.clean_compression();
    ASSERT_TRUE(wait_for([&] {
        const auto log = w.log_panel()->plain_text();
        return w.shot_clean_sidecar().has_value() || log.contains("Clean compression: no block grid") ||
               log.contains("Clean compression: Original kept") || log.contains("Clean compression: motion failed") ||
               log.contains("Clean compression: verification failed") || log.contains("Clean compression: ffmpeg failed");
    }, 180000)) << w.log_panel()->plain_text().toStdString();
    ASSERT_TRUE(w.shot_video() && w.shot_video()->stream);
    const auto side = w.shot_clean_sidecar();
    if (expected == "protected") {
        EXPECT_FALSE(side);
        EXPECT_EQ(w.shot_video()->path, source);
        EXPECT_TRUE(w.log_panel()->plain_text().contains("Original kept to protect depth"));
    } else if (expected == "motion" || expected == "spatial") {
        ASSERT_TRUE(side) << w.log_panel()->plain_text().toStdString();
        EXPECT_EQ(side->motion_radius > 0, expected == "motion");
        EXPECT_TRUE(side->original_lossy);
        EXPECT_TRUE(side->grid_after > 0);
        const auto& output = *w.shot_video()->stream;
        EXPECT_EQ(output.pix_fmt, "yuv420p10le");
        EXPECT_EQ(output.color_space, input.color_space);
        EXPECT_EQ(output.color_transfer, input.color_transfer);
        EXPECT_EQ(output.color_primaries, input.color_primaries);
        if (expected == "motion") {
            EXPECT_EQ(side->qp, 0);
            EXPECT_EQ(side->shadows, app::ShadowClean::Off);
            if (input.pix_fmt == "yuv420p10le") EXPECT_FALSE(side->fill_lossy.value_or(true));
        }
        const auto& pts = w.shot_video()->frame_times;
        ASSERT_FALSE(times.empty());
        ASSERT_EQ(pts.size(), times.size());
        for (std::size_t i = 0; i < pts.size(); ++i)
            EXPECT_NEAR(pts[i] - pts.front(), times[i] - times.front(), 0.001001);
    } else if (!side) {
        EXPECT_TRUE(w.log_panel()->plain_text().contains("Clean compression: no block grid"));
    }
    std::cout << "AUTO_OUTPUT=" << w.shot_video()->path.string() << std::endl;
}

TEST(CleanCompression, ReferenceMovieAuto) {
    const QString clip = qEnvironmentVariable("RUDRA_AUTO_CLIP");
    if (!clip.isEmpty()) {
        check_clean_movie(clip, qEnvironmentVariable("RUDRA_EXPECT_CLEAN"));
        return;
    }
    const auto ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    if (ffmpeg.isEmpty()) GTEST_SKIP() << "no ffmpeg";
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const auto src = tmp.filePath("ten.mp4");
    QProcess p;
    p.start(ffmpeg, {"-v", "error", "-f", "lavfi", "-i", "testsrc2=s=640x360:r=24:d=2,format=yuv420p10le",
                     "-c:v", "libx265", "-crf", "38", "-x265-params", "log-level=error:colorprim=bt709:transfer=bt709:colormatrix=bt709", src});
    ASSERT_TRUE(p.waitForFinished(60000));
    ASSERT_EQ(p.exitCode(), 0) << p.readAllStandardError().toStdString();
    check_clean_movie(src, "motion");
}

TEST(CleanCompression, VariableTimestampsAndProtectedAlpha) {
    const auto ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    if (ffmpeg.isEmpty()) GTEST_SKIP() << "no ffmpeg";
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const auto src = tmp.filePath("variable.mp4"), alpha = tmp.filePath("alpha.mkv");
    QProcess p;
    p.start(ffmpeg, {"-v", "error", "-f", "lavfi", "-i", "testsrc2=s=640x360:r=30:d=2", "-f", "lavfi",
                     "-i", "sine=d=2", "-vf", "select='lt(n,30)+eq(mod(n,3),0)'", "-fps_mode", "vfr", "-c:v", "libx264",
                     "-crf", "40", "-c:a", "aac", "-b:a", "48k", src});
    ASSERT_TRUE(p.waitForFinished(60000));
    ASSERT_EQ(p.exitCode(), 0) << p.readAllStandardError().toStdString();
    check_clean_movie(src, "spatial");
    p.start(ffmpeg, {"-v", "error", "-i", src, "-vf", "format=yuva444p12le,colorchannelmixer=aa=0.5,format=yuva444p12le",
                     "-an", "-c:v", "ffv1", "-level", "3", alpha});
    ASSERT_TRUE(p.waitForFinished(60000));
    ASSERT_EQ(p.exitCode(), 0) << p.readAllStandardError().toStdString();
    check_clean_movie(alpha, "protected");
}

TEST(CleanCompression, CleanMovieKeepsOriginalWithoutCreatingSidecar) {
    const QString clip = qEnvironmentVariable("RUDRA_CLEAN_CLIP");
    if (clip.isEmpty() || QStandardPaths::findExecutable("ffmpeg").isEmpty()) GTEST_SKIP() << "set RUDRA_CLEAN_CLIP";
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    w.open_media(clip);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }, 60000));
    ASSERT_TRUE(w.shot_video().has_value());
    ASSERT_FALSE(w.shot_clean_sidecar().has_value());
    const auto clean = QStringLiteral("Clean compression: no block grid to clean in ") + QFileInfo(clip).fileName();
    ASSERT_FALSE(w.log_panel()->plain_text().contains(clean));
    w.clean_compression();
    ASSERT_TRUE(wait_for([&] {
        return w.log_panel()->plain_text().contains(clean) || w.shot_clean_sidecar().has_value();
    }, 60000)) << w.log_panel()->plain_text().toStdString();
    EXPECT_TRUE(w.log_panel()->plain_text().contains(clean));
    EXPECT_TRUE(w.shot_video().has_value());
    EXPECT_FALSE(w.shot_clean_sidecar().has_value());
}
#endif

// 1.5 (4 Dec 2026): the pixel check (pixel_scan.hpp), what Check compression shows first.

namespace {
// 64 x 32: the left half dark with a codec's steps (each 8 x 8 block flat, a code apart from its neighbour, lifted
// they are far apart); the right half dark and smooth (a ramp, a code a pixel); the bottom row of blocks bright.
QImage scan_test_frame() {
    QImage img(64, 32, QImage::Format_RGB888);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            int c;
            if (y >= 24) c = 200;
            else if (x < 32) c = 20 + 6 * (((x / 8) + (y / 8)) % 2);
            else c = 20 + (x - 32);
            img.setPixel(x, y, qRgb(c, c, c));
        }
    return img;
}
}  // namespace

TEST(PixelScan, BlocksAreToldBlockyCleanOrNotShadow) {
    const QImage img = scan_test_frame();
    const auto luma = app::scan_luma(img);
    const auto s = app::scan_blocks(luma.data(), img.width(), img.height(), img.width());
    ASSERT_EQ(s.cols, 8);
    ASSERT_EQ(s.rows, 4);
    for (int bx = 0; bx < 8; ++bx) EXPECT_EQ(s.kind[std::size_t(s.index(bx, 3))], app::kBlockSkip) << bx;   // bright
    for (int by = 0; by < 3; ++by)
        for (int bx = 0; bx < 3; ++bx) EXPECT_EQ(s.kind[std::size_t(s.index(bx, by))], app::kBlockBlocky) << bx << "," << by;
    for (int by = 0; by < 3; ++by)
        for (int bx = 5; bx < 8; ++bx) EXPECT_EQ(s.kind[std::size_t(s.index(bx, by))], app::kBlockClean) << bx << "," << by;
    EXPECT_EQ(s.skip, 8);
    EXPECT_EQ(s.clean + s.blocky, 24);
    EXPECT_GT(s.blocky_share(), 0.3);
    // A step into a bright neighbour is the picture, not the codec: the dark block above the bright row is not blocky
    // because of it.
    const auto d = app::scan_block_detail(luma.data(), 64, 32, 64, 6, 2);
    for (double e : d.col_edge) EXPECT_EQ(e, 0.0);
    EXPECT_GT(app::scan_lift_code(20), 20.0);
    EXPECT_NEAR(app::scan_code_nits(255), 100.0, 1e-9);
}

TEST(PixelScan, TheScanCountsEveryBlockAndEndsOnACard) {
    QSettings().clear();
    QWidget host;
    host.resize(1200, 760);
    auto* v = new app::PixelScanView(&host);
    v->setGeometry(0, 0, 1200, 760);
    host.show();
    bool cleaned = false, closed = false;
    v->clean_requested = [&] { cleaned = true; };
    v->closed = [&] { closed = true; };
    v->start(scan_test_frame(), "test", 5.0);
    EXPECT_TRUE(v->active());
    EXPECT_FALSE(v->finished());
    EXPECT_FALSE(v->inspector()->isVisible());   // the loupe waits for the scan's first block
    EXPECT_TRUE(v->findChild<QPushButton*>("scanSkip")->isVisible());
    v->findChild<QPushButton*>("scanSkip")->click();   // Skip to result
    EXPECT_TRUE(v->finished());
    EXPECT_TRUE(v->inspector()->isVisible());   // on the worst block
    EXPECT_TRUE(v->inspector()->verdict_text().startsWith("Blocky"));
    EXPECT_FALSE(v->findChild<QPushButton*>("scanSkip")->isVisible());
    EXPECT_EQ(v->counted_blocky(), v->result().blocky);
    EXPECT_EQ(v->counted_clean(), v->result().clean);
    EXPECT_EQ(v->counted_skip(), v->result().skip);
    auto* go = v->findChild<QPushButton*>("scanGo");
    ASSERT_NE(go, nullptr);
    EXPECT_TRUE(go->isVisible());
    EXPECT_EQ(go->text(), "Clean the shadows");   // more than a tenth of the shadow blocks are blocky
    // A block chosen: the scan pauses there and the inspector reads it.
    v->select_block(v->result().index(6, 1));
    EXPECT_TRUE(v->paused());
    EXPECT_EQ(v->inspector()->block(), v->result().index(6, 1));
    EXPECT_TRUE(v->inspector()->verdict_text().startsWith("Clean"));
    v->select_worst();
    EXPECT_EQ(v->result().kind[std::size_t(v->selected_block())], app::kBlockBlocky);
    EXPECT_TRUE(v->inspector()->verdict_text().startsWith("Blocky"));
    // The I key hides the loupe, and it is remembered.
    QTest::keyClick(v, Qt::Key_I);
    EXPECT_FALSE(v->inspector()->isVisible());
    EXPECT_FALSE(QSettings().value("pixelScan/inspector", true).toBool());
    QTest::keyClick(v, Qt::Key_I);
    EXPECT_TRUE(v->inspector()->isVisible());
    // A click on the inspector is not a click on the picture under it.
    const int before = v->selected_block();
    QTest::mouseClick(v->inspector(), Qt::LeftButton, {}, QPoint(100, 120));
    EXPECT_EQ(v->selected_block(), before);
    // A click on the picture inspects that block.
    const QRectF p = v->picture_rect();
    QTest::mouseClick(v, Qt::LeftButton, {}, (p.topLeft() + QPointF(p.width() * 0.9, p.height() * 0.1)).toPoint());
    EXPECT_EQ(v->selected_block(), v->result().index(7, 0));
    go->click();
    EXPECT_TRUE(cleaned);
    EXPECT_TRUE(closed);
    EXPECT_FALSE(v->active());
}

TEST(PixelScan, TheLoupeSitsBesideItsBlockInsideThePicture) {
    QSettings().clear();
    QWidget host;
    host.resize(1200, 760);
    auto* v = new app::PixelScanView(&host);
    v->setGeometry(0, 0, 1200, 760);
    host.show();
    QImage img(640, 360, QImage::Format_RGB888);
    img.fill(QColor(20, 20, 20));
    v->start(img, "flat", 5.0);
    const auto& s = v->result();
    const QRect pic = v->picture_rect().toAlignedRect();
    for (const int b : {s.index(1, 1), s.index(s.cols - 2, 1), s.index(1, s.rows - 2), s.index(s.cols - 2, s.rows - 2),
                        s.index(s.cols / 2, s.rows / 2)}) {
        v->select_block(b);
        const QRect l = v->inspector()->geometry();
        EXPECT_TRUE(pic.adjusted(-1, -1, 1, 1).contains(l)) << b;           // never off the picture
        EXPECT_FALSE(l.intersects(v->block_rect(b).toAlignedRect())) << b;   // never over its own block
        const QPoint d = l.center() - v->block_rect(b).center().toPoint();
        EXPECT_LT(std::hypot(d.x(), d.y()), 420.0) << b;                    // and near it
    }
    EXPECT_FALSE(v->inspector()->verdict_text().isEmpty());
}

#ifdef RUDRA_HAVE_STILL_DECODE   // decode_dir(): the still decoder's golden files
TEST(PixelScan, CheckCompressionShowsThePixelCheckFirst) {
    QSettings().clear();
    app::MainWindow w(false);
    w.add_files({decode_dir() / "png8_rgb.png"});
    ASSERT_FALSE(w.frames().empty());
    ASSERT_TRUE(wait_for([&] { return w.frame_sdr() != nullptr; }, 20000));
    auto* stack = w.findChild<QStackedWidget*>("viewerStack");
    auto* scan = static_cast<app::PixelScanView*>(w.findChild<QWidget*>("pixelScan"));
    ASSERT_NE(stack, nullptr);
    ASSERT_NE(scan, nullptr);
    EXPECT_NE(stack->currentWidget(), scan);
    w.check_compression_visual();
    EXPECT_EQ(stack->currentWidget(), scan);
    EXPECT_TRUE(scan->active());
    QTest::keyClick(scan, Qt::Key_Escape);
    EXPECT_FALSE(scan->active());
    EXPECT_NE(stack->currentWidget(), scan);
}
#endif  // RUDRA_HAVE_STILL_DECODE

// ---- 1.5 final (4 Dec 2026, design audit approved by Ahmed) -----------------------------------------------------------

// Check compression opens on the result: no scan line to wait for, and the card's strength is the Shadows setting.
TEST(PixelScan, OpensOnTheResultWithTheStrengthOnTheCard) {
    QSettings().clear();
    QWidget host;
    host.resize(1200, 760);
    auto* v = new app::PixelScanView(&host);
    v->setGeometry(0, 0, 1200, 760);
    host.show();
    QString picked;
    v->strength_changed = [&](const QString& id) { picked = id; };
    v->start(scan_test_frame(), "test", 0.0);
    EXPECT_TRUE(v->finished());
    EXPECT_FALSE(v->findChild<QPushButton*>("scanSkip")->isVisible());
    EXPECT_TRUE(v->findChild<QPushButton*>("scanGo")->isVisible());
    EXPECT_TRUE(v->findChild<QPushButton*>("scanStrength_auto")->isChecked());
    v->findChild<QPushButton*>("scanStrength_standard")->click();
    EXPECT_EQ(picked, "standard");
    EXPECT_EQ(QSettings().value("clean/shadows").toString(), "standard");
    EXPECT_TRUE(v->findChild<QPushButton*>("scanStrength_standard")->isChecked());
    EXPECT_FALSE(v->findChild<QPushButton*>("scanStrength_auto")->isChecked());
    EXPECT_FALSE(v->findChild<QWidget*>("pixelScanCompare")->isVisible());
}

// After a clean: the same frame before and after, Before | After clean, and the share before -> after.
TEST(PixelScan, AfterACleanItComparesTheSameFrame) {
    QSettings().clear();
    QWidget host;
    host.resize(1200, 760);
    auto* v = new app::PixelScanView(&host);
    v->setGeometry(0, 0, 1200, 760);
    host.show();
    const QImage before = scan_test_frame();
    QImage after(before.size(), QImage::Format_RGB888);
    after.fill(QColor(20, 20, 20));   // cleaned flat: no block shows
    v->show_compare(before, after, "test, frame 1", "Standard");
    EXPECT_TRUE(v->comparing());
    EXPECT_TRUE(v->showing_after());
    EXPECT_GT(v->before_share(), 0.10);
    EXPECT_LT(v->after_share(), v->before_share());
    EXPECT_TRUE(v->findChild<QWidget*>("pixelScanCompare")->isVisible());
    EXPECT_EQ(v->result().blocky, 0);
    v->findChild<QPushButton*>("scanSideBefore")->click();
    EXPECT_FALSE(v->showing_after());
    EXPECT_GT(v->result().blocky, 0);
    auto* go = v->findChild<QPushButton*>("scanGo");
    EXPECT_EQ(go->text(), "Done");
    bool cleaned = false, closed = false;
    v->clean_requested = [&] { cleaned = true; };
    v->closed = [&] { closed = true; };
    go->click();
    EXPECT_FALSE(cleaned);   // Done closes; it does not clean again
    EXPECT_TRUE(closed);
}

namespace {
// A short sequence of PNG frames whose scene moves, with a hot pixel and a stuck red one in every frame.
std::vector<std::filesystem::path> dead_pixel_frames(const std::filesystem::path& dir, int n = 6) {
    std::filesystem::create_directories(dir);
    std::vector<std::filesystem::path> out;
    for (int i = 0; i < n; ++i) {
        QImage img(96, 64, QImage::Format_RGB888);
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const int v = std::min(255, 40 + ((x + 5 * i) * 120) / img.width() + ((x * 7 + y * 13 + i) % 5));
                img.setPixelColor(x, y, QColor(v, v, v));
            }
        img.setPixelColor(20, 10, QColor(255, 255, 255));
        img.setPixelColor(70, 40, QColor(255, 20, 20));
        const auto f = dir / QStringLiteral("dp_%1.png").arg(i + 1, 4, 10, QChar('0')).toStdString();
        img.save(QString::fromStdString(f.string()));
        out.push_back(f);
    }
    return out;
}
}  // namespace

TEST(DeadPixelsApp, CameraProfilesNeedIndependentRecordingsAndRejectInvalidMaps) {
    app::PixelProfile p{"Camera A", QSize(96, 64), {}};
    DeadPixel hot{20, 10, DeadPixelKind::Hot, 1, 1, 1, 12};
    const QByteArray a(64, 'a'), b(64, 'b');
    EXPECT_EQ(p.record({hot}, a, false), 1);
    EXPECT_EQ(p.record({hot}, a, false), 0);
    EXPECT_FALSE(p.spots.front().confirmed());
    auto other = hot;
    other.kind = DeadPixelKind::Dead;
    EXPECT_EQ(p.record({other}, b, false), 0);
    EXPECT_EQ(p.record({hot}, b, false), 1);
    EXPECT_TRUE(p.spots.front().repeated);
    auto loaded = app::PixelProfile::decode(p.encode());
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->size, QSize(96, 64));
    EXPECT_TRUE(loaded->spots.front().confirmed());
    EXPECT_EQ(loaded->spots.front().pixel.mask, kDeadPixelCentre);
    EXPECT_FALSE(app::PixelProfile::decode("[]"));
    EXPECT_FALSE(app::PixelProfile::decode(p.encode().replace("\"x\":20", "\"x\":96")));
    EXPECT_FALSE(app::PixelProfile::decode(p.encode().replace("1000000", "0")));
    EXPECT_FALSE(app::PixelProfile::decode(QByteArray(300000, 'x')));
    p.spots.push_back(p.spots.front());
    EXPECT_FALSE(app::PixelProfile::decode(p.encode()));
}

TEST(DeadPixelsApp, DarkCalibrationRequiresPersistentRealSamples) {
    std::vector<QByteArray> frames(12, QByteArray(96 * 64 * 3, char(8)));
    for (auto& frame : frames) frame[3 * (10 * 96 + 20)] = char(-1);
    auto sample = app::inspect_pixel_samples(frames, 96, 64);
    ASSERT_TRUE(sample.dark);
    EXPECT_EQ(sample.capture.size(), 64);
    EXPECT_FALSE(app::inspect_pixel_samples(frames, 64, 64).dark);
    frames[6].fill(char(100));
    EXPECT_FALSE(app::inspect_pixel_samples(frames, 96, 64).dark);
    frames.resize(4);
    EXPECT_FALSE(app::inspect_pixel_samples(frames, 96, 64).dark);
    app::PixelProfile p{"Camera B", QSize(96, 64), {}};
    DeadPixel stuck{20, 10, DeadPixelKind::Stuck, 1, 0, 0, 12};
    auto black = stuck;
    black.x = 23;
    black.kind = DeadPixelKind::Dead;
    auto manual = stuck;
    manual.x = 36;
    manual.by_hand = true;
    EXPECT_EQ(p.record({stuck, black, manual}, sample.capture, true), 1);
    ASSERT_EQ(p.spots.size(), 1u);
    EXPECT_TRUE(p.spots.front().calibrated);
}

TEST(DeadPixelsApp, CameraProfileStagesAReviewWithoutApplyingTheFix) {
    QSettings().clear();
    app::PixelProfile p{"Camera C", QSize(96, 64), {}};
    DeadPixel hot{20, 10, DeadPixelKind::Hot, 1, 1, 1, 12};
    ASSERT_EQ(p.record({hot}, QByteArray(64, 'c'), true), 1);
    const auto id = QString::fromLatin1(QCryptographicHash::hash(p.name.toUtf8(), QCryptographicHash::Sha256).toHex());
    QSettings().setValue("deadPixels/profiles/" + id, p.encode());
    app::DeadPixelView view;
    QImage frame(96, 64, QImage::Format_RGB888);
    frame.fill(Qt::black);
    frame.setPixelColor(20, 10, Qt::white);
    view.show_result(frame, 96, 64, {}, 12, false, "Camera C test");
    int edits = 0;
    view.fix_changed = [&](bool) { ++edits; };
    auto* profiles = view.findChild<QPushButton*>("deadCameraProfiles");
    ASSERT_NE(profiles, nullptr);
    EXPECT_TRUE(profiles->isHidden());   // 1.5.2: not offered until the recording works on a real camera
    auto inspect = [&](bool expected) {
        QTimer::singleShot(0, &view, [expected] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            if (expected && qEnvironmentVariableIsSet("RUDRA_PROFILE_GRAB"))
                EXPECT_TRUE(dialog->grab().save(qEnvironmentVariable("RUDRA_PROFILE_GRAB")));
            auto* use = dialog->findChild<QPushButton*>("cameraProfileUse");
            EXPECT_EQ(use && use->isEnabled(), expected);
            if (expected && use && use->isEnabled()) use->click();
            else dialog->reject();
        });
        profiles->click();
    };
    inspect(true);
    ASSERT_EQ(view.chosen().size(), 1u);
    EXPECT_EQ(view.chosen().front().x, 20);
    EXPECT_EQ(edits, 0);
    view.show_result(frame, 192, 128, {}, 12, false, "Other resolution");
    inspect(false);
    EXPECT_TRUE(view.chosen().empty());
    QSettings().clear();
}

TEST(DeadPixelsApp, IntermittentEvidenceExpandsToFortyEightDistinctSamples) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "PNG sequence requires still decode";
#else
    QSettings().clear();
    const auto files = dead_pixel_frames(fresh_dir("dead-adaptive"), 48);
    for (int i = 0; i < 48; ++i) {
        QImage img(96, 64, QImage::Format_RGB888);
        img.fill(QColor(40 + i, 40 + i, 40 + i));
        if (i != 4 && i != 6 && i != 10 && i != 15) img.setPixelColor(20, 10, Qt::white);
        ASSERT_TRUE(img.save(QString::fromStdString(files[std::size_t(i)].string())));
    }
    Window win("full");
    auto& w = win.w;
    w.add_files(files);
    ASSERT_TRUE(wait_for([&] { return w.frame_sdr() != nullptr; }, 20000));
    w.open_dead_pixels();
    ASSERT_TRUE(wait_for([&] { return w.log_panel()->plain_text().contains("Dead pixels: 48 frames read"); }, 20000))
        << w.log_panel()->plain_text().toStdString();
    ASSERT_EQ(w.dead_pixels_found().size(), 1u);
    EXPECT_EQ(w.dead_pixels_found().front().frames, 44);
    EXPECT_NE(w.dead_pixels_found().front().doubt, DeadPixelDoubt::None);
    auto* view = static_cast<app::DeadPixelView*>(w.findChild<QWidget*>("deadPixels"));
    ASSERT_TRUE(view && view->trace(0));
    const auto& stood = view->trace(0)->stood;
    ASSERT_EQ(stood.size(), 48u);
    EXPECT_FALSE(stood[4]);
    EXPECT_TRUE(stood[5]);
    EXPECT_FALSE(stood[6]);
    EXPECT_TRUE(view->chosen().empty());
#endif
}

TEST(DeadPixelsApp, SingleKeyframeMovieSamplesTheWholeShot) {
    QSettings().clear();
    const auto ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    if (ffmpeg.isEmpty()) GTEST_SKIP() << "no ffmpeg";
    QTemporaryDir dir;
    const QString path = dir.filePath("single.mp4");
    QProcess make;
    make.start(ffmpeg, {"-v", "error", "-f", "lavfi", "-i", "color=gray:s=400x240:r=24:d=2",
        "-vf", "drawbox=x=110:y=50:w=1:h=1:c=white:t=fill,drawbox=x=285:y=136:w=1:h=1:c=white:t=fill:enable='lt(n,15)'",
        "-c:v", "libx264", "-crf", "12", "-g", "250", "-sc_threshold", "0", path});
    ASSERT_TRUE(make.waitForFinished(60000));
    ASSERT_EQ(make.exitCode(), 0) << make.readAllStandardError().toStdString();
    Window win("full");
    auto& w = win.w;
    w.open_media(path);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }, 20000));
    w.open_dead_pixels();
    ASSERT_TRUE(wait_for([&] { return w.log_panel()->plain_text().contains("Dead pixels: 12 frames read"); }, 30000))
        << w.log_panel()->plain_text().toStdString();
    ASSERT_EQ(w.dead_pixels_found().size(), 1u);
    EXPECT_EQ(w.dead_pixels_found().front().x, 110);
}

TEST(DeadPixelsApp, AReplacedSequenceDoesNotInheritAnOldCorrection) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "PNG sequence requires still decode";
#else
    QSettings().clear();
    const auto dir = fresh_dir("dead-replacement");
    const auto files = dead_pixel_frames(dir);
    {
        Window win("full");
        auto& w = win.w;
        w.add_files(files);
        ASSERT_TRUE(wait_for([&] { return w.frame_sdr() != nullptr; }, 20000));
        w.open_dead_pixels();
        ASSERT_TRUE(wait_for([&] { return w.dead_pixels_found().size() == 2; }, 20000));
        w.set_dead_pixel_fix(true);
        ASSERT_TRUE(w.dead_pixel_fix_on());
    }
    {
        Window win("full");
        win.w.add_files(files);
        ASSERT_TRUE(wait_for([&] { return win.w.frame_sdr() != nullptr; }, 20000));
        EXPECT_TRUE(win.w.dead_pixel_fix_on());
    }
    QImage replacement(96, 64, QImage::Format_RGB888);
    replacement.fill(Qt::black);
    ASSERT_TRUE(replacement.save(QString::fromStdString(files.front().string())));
    Window win("full");
    win.w.add_files(files);
    ASSERT_TRUE(wait_for([&] { return win.w.frame_sdr() != nullptr; }, 20000));
    EXPECT_FALSE(win.w.dead_pixel_fix_on());
#endif
}

TEST(DeadPixelsApp, FindsTheSensorsPixelsAndFixesThemInEveryFrame) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode";   // its frames are PNG files
#else
    QSettings().clear();
    app::MainWindow w(false);
    w.resize(1600, 1000);
    w.show();
    w.add_files(dead_pixel_frames(fresh_dir("dead-pixels")));
    ASSERT_EQ(w.frames().size(), 6u);
    ASSERT_TRUE(wait_for([&] { return w.frame_sdr() != nullptr; }, 20000));
    auto* row = w.findChild<QPushButton*>("healthDead");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->text(), "Find");
    auto* stack = w.findChild<QStackedWidget*>("viewerStack");
    auto* view = static_cast<app::DeadPixelView*>(w.findChild<QWidget*>("deadPixels"));
    ASSERT_NE(view, nullptr);
    row->click();
    EXPECT_EQ(stack->currentWidget(), view);
    ASSERT_TRUE(wait_for([&] { return !w.dead_pixels_found().empty(); }, 20000));
    ASSERT_EQ(w.dead_pixels_found().size(), 2u);
    ASSERT_TRUE(wait_for([&] { return view->pixels().size() == 2u; }, 5000));
    EXPECT_EQ(view->pixels()[0].x, 20);
    EXPECT_EQ(view->pixels()[0].kind, DeadPixelKind::Hot);
    EXPECT_EQ(view->pixels()[1].kind, DeadPixelKind::Stuck);
    EXPECT_EQ(w.findChild<QLabel*>("deadHead")->text(), "2 dead pixels found");
    auto* fix = view->findChild<QPushButton*>("deadFix");
    EXPECT_EQ(fix->text(), "Fix 2 pixels in every frame");
    fix->click();
    EXPECT_TRUE(w.dead_pixel_fix_on());
    EXPECT_TRUE(view->showing_after());
    EXPECT_EQ(fix->text(), "Undo the fix");
    EXPECT_TRUE(w.findChild<QLabel*>("healthDeadLine")->text().startsWith("Fixed: 2 pixels"));
    // The frames decode again with the fix: the hot pixel is its neighbours' now.
    ASSERT_TRUE(wait_for([&] {
        const SdrImage* s = w.frame_sdr();
        return s && s->buffer().at(0, 10, 20) < 0.9f;
    }, 20000));
    // Kept with the shot, for the next time it is opened.
    bool kept = false;
    for (const QString& k : QSettings().allKeys()) kept = kept || k.startsWith("deadPixels/fix/");
    EXPECT_TRUE(kept);
    QTest::keyClick(view, Qt::Key_Escape);
    EXPECT_NE(stack->currentWidget(), view);
    w.set_dead_pixel_fix(false);
    EXPECT_FALSE(w.dead_pixel_fix_on());
#endif
}

// 5 Dec 2026 (accuracy review): a spot the finder cannot tell from the scene is listed, marked, and left out of the fix
// until it is ticked.
TEST(DeadPixelsApp, ASpotThatCouldBeTheSceneIsLeftOutUntilTicked) {
    QSettings().clear();
    app::DeadPixelView view;
    view.resize(1200, 800);
    QImage frame(96, 64, QImage::Format_RGB888);
    frame.fill(QColor(90, 90, 90));
    DeadPixel sure{20, 10, DeadPixelKind::Hot, 1.f, 1.f, 1.f, 12};
    DeadPixel maybe{70, 40, DeadPixelKind::Hot, 1.f, 1.f, 1.f, 12};
    maybe.doubt = DeadPixelDoubt::StillArea;
    std::vector<bool> fixes;
    view.fix_changed = [&](bool on) { fixes.push_back(on); };
    view.show_result(frame, 96, 64, {sure, maybe}, 12, false, "test");
    ASSERT_EQ(view.pixels().size(), 2u);
    EXPECT_TRUE(view.included(0));
    EXPECT_FALSE(view.included(1));
    ASSERT_EQ(view.chosen().size(), 1u);
    EXPECT_EQ(view.chosen()[0].x, 20);
    auto* fix = view.findChild<QPushButton*>("deadFix");
    ASSERT_NE(fix, nullptr);
    EXPECT_EQ(fix->text(), "Fix 1 pixel in every frame");
    EXPECT_TRUE(view.findChild<QLabel*>("deadIntro")->text().contains("could be small lights"));
    view.select(1);
    auto* tick = view.findChild<QCheckBox*>("deadInclude");
    ASSERT_NE(tick, nullptr);
    EXPECT_FALSE(tick->isChecked());
    tick->setChecked(true);   // the user looked: it is the sensor's
    EXPECT_TRUE(view.included(1));
    EXPECT_EQ(fix->text(), "Fix 2 pixels in every frame");
    fix->click();
    ASSERT_FALSE(fixes.empty());
    EXPECT_TRUE(fixes.back());
    // Reopened with the fix on: what is in the fix is ticked, whatever the doubt.
    view.show_result(frame, 96, 64, {sure, maybe}, 12, true, "test", {maybe});
    EXPECT_FALSE(view.included(0));
    EXPECT_TRUE(view.included(1));
}

// 5 Dec 2026: a click on a pixel the finder did not list adds it, ticked; a click on plain picture adds nothing.
TEST(DeadPixelsApp, AClickAddsAPixelTheFinderMissed) {
    QSettings().clear();
    app::DeadPixelView view;
    view.resize(1200, 800);
    QImage frame(96, 64, QImage::Format_RGB888);
    frame.fill(QColor(90, 90, 90));
    frame.setPixelColor(30, 20, QColor(255, 255, 255));
    std::vector<DeadPixel> told;
    view.pixels_changed = [&](const std::vector<DeadPixel>& px) { told = px; };
    view.show_result(frame, 96, 64, {}, 12, false, "test");
    ASSERT_TRUE(view.pixels().empty());
    const QRectF p = view.picture_rect();
    auto at = [&](double x, double y) {
        return QPoint(int(p.left() + (x + 0.5) / 96.0 * p.width()), int(p.top() + (y + 0.5) / 64.0 * p.height()));
    };
    QTest::mouseClick(&view, Qt::LeftButton, {}, at(70, 50));   // plain grey
    EXPECT_TRUE(view.pixels().empty());
    QTest::mouseClick(&view, Qt::LeftButton, {}, at(31, 21));   // a pixel off: it finds the hot one
    ASSERT_EQ(view.pixels().size(), 1u);
    EXPECT_EQ(view.pixels()[0].x, 30);
    EXPECT_EQ(view.pixels()[0].y, 20);
    EXPECT_TRUE(view.pixels()[0].by_hand);
    EXPECT_TRUE(view.included(0));
    ASSERT_EQ(told.size(), 1u);
    EXPECT_EQ(view.findChild<QPushButton*>("deadFix")->text(), "Fix 1 pixel in every frame");
    QTest::mouseClick(&view, Qt::LeftButton, {}, at(30, 20));   // its ring: selects it, adds nothing
    EXPECT_EQ(view.pixels().size(), 1u);
}

// 10 Dec 2026 (approved design, the real-frame page): with the finder's evidence the page shows a magnified bubble for
// each spot, the "same place, every frame read" strip with its player, the chart, and the Stands out and Lifted views.
TEST(DeadPixelsApp, TheEvidenceShowsBubblesTheStripAndTheViews) {
    QSettings().clear();
    app::DeadPixelView view;
    view.resize(1400, 900);
    std::vector<PlanarBuffer> frames;
    for (int i = 0; i < 4; ++i) {
        PlanarBuffer b(3, 64, 96);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 96; ++x)
                for (int c = 0; c < 3; ++c) b.at(c, y, x) = 0.2f + 0.3f * float((x + 9 * i) % 96) / 96.f;
        for (int c = 0; c < 3; ++c) b.at(c, 10, 20) = 1.f, b.at(c, 40, 70) = 1.f;
        frames.push_back(std::move(b));
    }
    const DeadPixel hot{20, 10, DeadPixelKind::Hot, 1.f, 1.f, 1.f, 4};
    const DeadPixel other{70, 40, DeadPixelKind::Hot, 1.f, 1.f, 1.f, 4};
    const std::vector<DeadPixel> found{other, hot};   // the finder's order; the page sorts them
    std::vector<DeadPixelTrace> traces;
    for (const auto& b : frames) add_dead_pixel_traces(b, found, traces);
    std::vector<std::uint8_t> stood(std::size_t(96 * 64), 0);
    stood[std::size_t(10 * 96 + 20)] = 4, stood[std::size_t(40 * 96 + 70)] = 4, stood[std::size_t(30 * 96 + 50)] = 1;
    QImage frame(96, 64, QImage::Format_RGB888);
    frame.fill(QColor(90, 90, 90));
    frame.setPixelColor(20, 10, Qt::white);
    frame.setPixelColor(70, 40, Qt::white);
    view.set_evidence(found, traces, stood, 96, 64);
    view.show_result(frame, 96, 64, found, 4, false, "test");
    view.show();
    ASSERT_EQ(view.pixels().size(), 2u);
    EXPECT_EQ(view.pixels()[0].x, 20) << "sorted top first";
    ASSERT_NE(view.trace(0), nullptr) << "the trace follows its spot through the sort";
    EXPECT_EQ(view.trace(0)->code.size(), 4u);
    EXPECT_EQ(view.trace(0)->patch.size(), 4u);
    const QRectF pic = view.picture_rect(), strip = view.strip_rect();
    ASSERT_FALSE(strip.isEmpty());
    EXPECT_LT(pic.bottom(), strip.top()) << "the strip sits under the picture";
    for (int i = 0; i < 2; ++i) {
        const QPointF b = view.bubble_centre(i);
        EXPECT_TRUE(pic.contains(b)) << i;
        EXPECT_GT(QLineF(b, view.on_screen(view.pixels()[std::size_t(i)])).length(), 50.0) << i;
    }
    EXPECT_GT(QLineF(view.bubble_centre(0), view.bubble_centre(1)).length(), 100.0) << "bubbles do not overlap";
    // A click on a bubble picks its spot.
    view.select(1);
    QTest::mouseClick(&view, Qt::LeftButton, {}, view.bubble_centre(0).toPoint());
    EXPECT_EQ(view.selected(), 0);
    // The views.
    auto* stands = view.findChild<QPushButton*>("deadModeStands");
    auto* lifted = view.findChild<QPushButton*>("deadModeLifted");
    ASSERT_NE(stands, nullptr);
    ASSERT_NE(lifted, nullptr);
    EXPECT_TRUE(stands->isEnabled());
    stands->click();
    EXPECT_EQ(view.mode(), app::DeadPixelView::Mode::StandsOut);
    lifted->click();
    EXPECT_EQ(view.mode(), app::DeadPixelView::Mode::Lifted);
    EXPECT_FALSE(view.grab().toImage().isNull());
    // The player moves on through the frames read.
    const int was = view.playing();
    EXPECT_TRUE(wait_for([&] { return view.playing() != was; }, 3000));
    EXPECT_TRUE(view.findChild<QWidget*>("deadChart")->isVisible());
    // Without evidence (an older result, or one added by hand): the rings and the list, no strip, no Stands out.
    view.set_evidence({}, {}, {}, 0, 0);
    view.show_result(frame, 96, 64, found, 4, false, "test");
    EXPECT_TRUE(view.strip_rect().isEmpty());
    EXPECT_FALSE(stands->isEnabled());
    EXPECT_EQ(view.trace(0), nullptr);
    EXPECT_FALSE(view.findChild<QWidget*>("deadChart")->isVisible());
}

#ifdef RUDRA_HAVE_STILL_DECODE   // decode_dir(): the still decoder's golden files
TEST(DeadPixelsApp, AStillCannotTell) {
    QSettings().clear();
    app::MainWindow w(false);
    w.add_files({decode_dir() / "png8_rgb.png"});
    ASSERT_TRUE(wait_for([&] { return w.frame_sdr() != nullptr; }, 20000));
    w.open_dead_pixels();
    auto* view = static_cast<app::DeadPixelView*>(w.findChild<QWidget*>("deadPixels"));
    ASSERT_TRUE(wait_for([&] { return w.findChild<QLabel*>("deadHead")->text() == "No dead pixels found"; }, 20000));
    EXPECT_TRUE(view->pixels().empty());
    EXPECT_FALSE(view->findChild<QPushButton*>("deadFix")->isVisible());
}
#endif  // RUDRA_HAVE_STILL_DECODE

// The toolbar is one row: the shot, the tabs, Auto and the one blue button; the rest is in the menus.
TEST(AppLayout, OneToolbarAndOneBlueButton) {
    QSettings().clear();
    Window win("full");
    auto* render = win.w.findChild<QPushButton*>("tbRender");
    auto* autob = win.w.findChild<QPushButton*>("tbAuto");
    ASSERT_NE(render, nullptr);
    ASSERT_NE(autob, nullptr);
    EXPECT_TRUE(win.shown(render));
    EXPECT_TRUE(win.shown(autob));
    EXPECT_EQ(render->property("role").toString(), "primary");
    QWidget* bar = win.get("toolbar");
    int primaries = 0;
    for (auto* b : bar->findChildren<QPushButton*>())
        if (win.shown(b) && b->property("role").toString() == "primary") ++primaries;
    EXPECT_EQ(primaries, 1);
    for (const char* id : {"probeBtn", "wsSimple", "devicePill", "iScopes", "iExport", "iHelp"})
        EXPECT_FALSE(win.shown(win.get(id))) << id;
    EXPECT_TRUE(win.shown(win.get("iCheck")));   // 10 Dec 2026: Check this computer stays on the toolbar, with its dot
    for (const char* id : {"workspace_simple", "workspace_full", "showProbe", "showLog", "fileExport"})
        EXPECT_NE(win.w.findChild<QAction*>(id), nullptr) << id;
    win.w.findChild<QAction*>("workspace_simple")->trigger();
    EXPECT_EQ(win.w.workspace(), "simple");
    win.w.findChild<QAction*>("workspace_full")->trigger();
    EXPECT_EQ(win.w.workspace(), "full");
    // Source: the curve is one menu; Picture health holds Check compression and Dead pixels.
    auto* curve = win.w.findChild<QComboBox*>("sourceCurveCombo");
    ASSERT_NE(curve, nullptr);
    auto* health = win.get("recHealthCard");
    ASSERT_NE(health, nullptr);
    EXPECT_TRUE(health->isAncestorOf(win.get("sourceCompression")));
    EXPECT_TRUE(health->isAncestorOf(win.get("healthDead")));
}

// ── 1.5 final, the second design audit (5 Dec 2026): the window as the Reconstruct board draws it ──
TEST(AppSecondAudit, TheWindowIsTheReconstructBoard) {
    Window win("full");
    auto& w = win.w;
    // The sidebar as Photos has it: LIBRARY, then the artist's bins, then CLIPS, and the model at its foot.
    auto* panel = find<app::MediaPanel>(w, "mediaPanel");   // no Q_OBJECT: findChild<app::MediaPanel*> does not compile (Qt 6.8)
    ASSERT_NE(panel, nullptr);
    EXPECT_TRUE(panel->sidebar());
    EXPECT_EQ(win.box(win.get("railLeft"))[2], 240);
    EXPECT_TRUE(win.shown(win.get("mediaClipsHead")));
    for (const char* id : {"mediaHead", "mediaSearch", "mediaKind", "mediaInfoBtn"}) EXPECT_FALSE(win.shown(win.get(id))) << id;
    EXPECT_TRUE(win.shown(win.get("bin:all")));
    EXPECT_TRUE(win.shown(win.get("bin:smart:clipped")) || win.get("bin:smart:clipped") == nullptr);
    EXPECT_TRUE(win.shown(win.get("modelCard")));
    // The full panel is one menu entry away, and comes back.
    panel->set_sidebar(false);
    EXPECT_TRUE(win.shown(win.get("mediaSearch")));
    EXPECT_EQ(win.box(win.get("railLeft"))[2], 264);
    panel->set_sidebar(true);
    EXPECT_FALSE(win.shown(win.get("mediaSearch")));

    // The viewer's pill drives the session: Wipe (SDR | RUDRA), SDR, HDR only and the view exposure, never the grade.
    const std::string params = w.session().params_json();
    w.findChild<QPushButton*>("pillHdr")->click();
    EXPECT_FALSE(w.session().wipe.has_value());
    EXPECT_EQ(w.session().show, "model");
    w.findChild<QPushButton*>("pillWipe")->click();
    EXPECT_TRUE(w.session().wipe.has_value());
    EXPECT_EQ(w.session().wipe_left, "sdr_203");
    EXPECT_EQ(w.session().wipe_right, "model");
    EXPECT_TRUE(w.findChild<QPushButton*>("pillWipe")->isChecked());
    w.findChild<QPushButton*>("pillWipe")->click();   // off again: the HDR
    EXPECT_FALSE(w.session().wipe.has_value());
    w.findChild<QSlider*>("pillEv")->setValue(-20);
    EXPECT_DOUBLE_EQ(w.session().view_ev, -2.0);
    EXPECT_EQ(w.findChild<QLabel*>("pillEvValue")->text(), "-2.0 EV");
    w.session().reset_viewer();
    EXPECT_EQ(w.session().params_json(), params);

    // The strip: one row, 88 px: the timecode, Play, the filmstrip, the count.
    auto* bar = win.get("timelineBar");
    EXPECT_EQ(win.box(win.get("transport"))[3], 68);
    EXPECT_EQ(win.get("scrub")->parentWidget(), bar);
    EXPECT_TRUE(win.shown(win.get("btnPlay")));
    EXPECT_FALSE(win.shown(win.get("timelineLoop")));

    // The inspector: Source, Picture health (Check, Find), Highlights' three switches, and Render at its foot.
    EXPECT_EQ(w.findChild<QPushButton*>("sourceCheckCompression")->text(), "Check");
    EXPECT_TRUE(w.findChild<QWidget*>("healthIconCompression") != nullptr);
    EXPECT_TRUE(w.findChild<QWidget*>("healthIconDead") != nullptr);
    for (const char* id : {"recHighlightsCard", "hlCleanSkies", "hlSuperWhites", "hlAiFill"}) EXPECT_TRUE(win.shown(win.get(id))) << id;
    for (const bool on : {true, false, true, false}) {   // 1.5.2: the switch follows AI generation wherever it is changed
        w.set_deliver("ai_generation", on ? "1" : "0");
        EXPECT_EQ(dynamic_cast<app::CheckRow*>(win.get("hlAiFill"))->on(), on);
    }
    const bool skies = w.session().grade.clean_skies;
    auto* cs = dynamic_cast<app::CheckRow*>(win.get("hlCleanSkies"));
    ASSERT_NE(cs, nullptr);
    EXPECT_EQ(cs->on(), skies);
    QTest::mouseClick(cs, Qt::LeftButton);
    QApplication::processEvents();
    EXPECT_EQ(w.session().grade.clean_skies, !skies);
    EXPECT_EQ(cs->on(), !skies);
    QTest::mouseClick(cs, Qt::LeftButton);
    EXPECT_EQ(w.session().grade.clean_skies, skies);
    auto* render = w.findChild<QPushButton*>("inspectorRender");
    ASSERT_NE(render, nullptr);
    EXPECT_TRUE(win.shown(render));
    EXPECT_TRUE(render->text().startsWith("Add to Queue"));   // every render starts in Batch
    EXPECT_EQ(w.findChild<QPushButton*>("tbRender")->text(), "Add to Queue");
    EXPECT_FALSE(render->isEnabled());   // no shot open
    // Simple keeps its own flow: no pill, no Render at the inspector's foot.
    w.set_workspace("simple");
    QApplication::processEvents();
    EXPECT_FALSE(win.shown(win.get("viewerPill")));
    EXPECT_FALSE(win.shown(render));
    w.set_workspace("full");
    QSettings().clear();
}

// 1.5 final (Ahmed, 5 Dec 2026: every render starts in Batch): Batch renders the analytic route too, without the
// learned model: the shot takes its analytic settings with it, and its EXR sequence is written on the CPU.
TEST(AppSecondAudit, TheMKeyAddsToBatchInFull) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode";
#else
    const auto root = fresh_dir("m-key");
    std::filesystem::create_directories(root / "shot");
    for (int i = 0; i < 2; ++i) {
        QImage img(16, 9, QImage::Format_RGB888);
        img.fill(QColor(90, 90, 90));
        ASSERT_TRUE(img.save(QString::fromStdString((root / "shot" / ("f_" + std::to_string(i + 1) + ".png")).string())));
    }
    app::MainWindow w(false);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    w.set_workspace("full");
    w.open_source(QString::fromStdString((root / "shot").string()), true);
    ASSERT_TRUE(wait_for([&] { return w.frames().size() == 2; }));
    w.set_deliver("source", "analytic");
    w.set_deliver("output", "sequence");
    QSettings().setValue("batch/renderDir", QString::fromStdString((root / "renders").string()));
    for (const auto& j : w.batch_queue().jobs()) w.batch_queue().remove({j.id});
    ASSERT_TRUE(w.action("master")->isEnabled());
    w.action("master")->trigger();   // M: into Batch, nothing rendered here
    EXPECT_FALSE(w.mastering());
    ASSERT_EQ(w.batch_queue().jobs().size(), 1u);
    EXPECT_TRUE(w.batch_queue().jobs().front().analytic);
    EXPECT_FALSE(std::filesystem::exists(root / "renders"));
    w.batch_queue().remove({w.batch_queue().jobs().front().id});
    QSettings().clear();
    std::filesystem::remove_all(root);
#endif
}

TEST(Colorist, ColdLearnedPlayback) {
    const QString base = qEnvironmentVariable("RUDRA_COLD_MOVIE");
    if (base.isEmpty()) GTEST_SKIP() << "Requires a test movie and a local ACES package";
    QSettings().clear();
    QSettings st;
    st.setValue("cache/diskOn", false);
    st.setValue("aces/playCacheMB", qEnvironmentVariableIntValue("RUDRA_COLD_MB"));
    st.setValue("aces/prefetch", false);
    st.setValue("firstRun/done", true);
    st.setValue("aces/cli", qEnvironmentVariable("RUDRA_NATIVE_VIDEO"));
    st.setValue("model/roots", QStringList{qEnvironmentVariable("RUDRA_TEST_ACES_PACKAGE")});
    app::MainWindow w(false);
    w.set_workspace("full");
    w.apply_studio_style();
    w.show();
    w.rescan_models();
    ASSERT_TRUE(w.have_aces_package());
    w.preload_aces_engine();
    auto* engine = w.aces_engine();
    ASSERT_TRUE(wait_for([&]{return engine->state() != app::AcesEngine::State::Loading;},60000));
    ASSERT_EQ(engine->state(), app::AcesEngine::State::Ready) << engine->status_text().toStdString();
    if (const int side = qEnvironmentVariableIntValue("RUDRA_COLD_SIDE"); side > 0) w.set_playback_side(side);
    QElapsedTimer opening;
    opening.start();
    w.open_source(base, true);
    ASSERT_TRUE(wait_for([&]{ return w.frame_count() >= 18 && w.aces_shown() == 0; },60000));
    printf("open to frame zero %lld ms\n", static_cast<long long>(opening.elapsed()));
    ASSERT_EQ(w.aces_cached_frames(), 0);
    QElapsedTimer timer;
    timer.start();
    w.run("play");
    const int last = std::clamp(qEnvironmentVariableIntValue("RUDRA_COLD_FRAMES"), 15, int(w.frame_count()) - 3);
    // Observe each completed playback tick directly. Polling on a separate
    // timer can miss a tick if Windows coalesces events under load.
    auto* clock = w.findChild<QTimer*>("learnedPlaybackClock");
    if (w.playback_side() == 256) ASSERT_TRUE(clock && w.aces_realtime_playing());
    qint64 first_ms = 0;
    for (int i=1; i<=last; ++i) {
        if (clock && w.aces_realtime_playing()) {
            QEventLoop loop;
            QObject::connect(clock, &QTimer::timeout, &loop, [&] {
                if (w.aces_shown() >= i) loop.quit();
            });
            QTimer::singleShot(20000, &loop, &QEventLoop::quit);
            loop.exec();
        } else {
            ASSERT_TRUE(wait_for([&]{ return w.aces_shown() >= i; },20000));
        }
        ASSERT_EQ(w.aces_shown(), i);
        if (i == 1) first_ms = timer.elapsed();
        printf("cold %d %lld ms side %d cache %d\n", i, static_cast<long long>(timer.elapsed()), w.playback_side(), w.aces_cached_frames());
    }
    const double fps = 1000.0 * (last - 1) / std::max<qint64>(1, timer.elapsed() - first_ms);
    printf("uncached playback %.3f fps after first frame\n", fps);
    if (const int target = qEnvironmentVariableIntValue("RUDRA_COLD_TARGET"); target > 0)
        EXPECT_NEAR(fps, target, target * 0.02);
    if (w.aces_playing() || w.aces_realtime_playing()) w.run("play");
    EXPECT_FALSE(w.aces_playing());
    ASSERT_TRUE(wait_for([&]{ return w.aces_shown()==last && w.aces_preview() && w.aces_preview()->width()>w.playback_side(); },30000));
    // Replay the prefix, crossing into fresh inference if it was evicted.
    w.run("first");
    ASSERT_TRUE(wait_for([&]{ return w.aces_shown()==0; },30000));
    timer.restart();
    w.run("play");
    ASSERT_TRUE(w.aces_realtime_playing());
    ASSERT_TRUE(wait_for([&]{ return w.aces_shown()>0; },5000));
    printf("prepared prefix first frame %lld ms\n", static_cast<long long>(timer.elapsed()));
    ASSERT_TRUE(wait_for([&]{ return w.aces_shown()>last; },15000));
    if (w.playback_side() == 256) EXPECT_TRUE(w.aces_realtime_playing());
    else EXPECT_TRUE(w.aces_playing());
    w.run("play");
    EXPECT_FALSE(w.aces_playing());
    EXPECT_FALSE(w.aces_realtime_playing());
}

TEST(Batch, FullWorkspaceLearnedHdr10RoundTrip) {
    const QString base = qEnvironmentVariable("RUDRA_COLORIST");
    if (base.isEmpty()) GTEST_SKIP() << "Requires input.mkv and a local ACES package";
    QSettings().clear();
    QSettings st;
    st.setValue("batch/file", base + "/jobs-" + QString::number(QCoreApplication::applicationPid()) + ".json");
    st.setValue("firstRun/done", true);
    st.setValue("aces/cli", qEnvironmentVariable("RUDRA_NATIVE_VIDEO"));
    st.setValue("model/roots", QStringList{qEnvironmentVariable("RUDRA_TEST_ACES_PACKAGE")});
    app::MainWindow w(false);
    w.set_workspace("full");
    w.show();
    w.rescan_models();
    ASSERT_TRUE(w.have_aces_package());
    w.preload_aces_engine();
    auto* engine = w.aces_engine();
    ASSERT_TRUE(wait_for([&]{return engine->state() != app::AcesEngine::State::Loading;},60000));
    ASSERT_EQ(engine->state(), app::AcesEngine::State::Ready) << engine->status_text().toStdString();
    w.open_source(base + "/input.mkv", true);
    ASSERT_TRUE(wait_for([&]{return w.frame_count() == 48u;},30000)) << status_of(w).toStdString();
    EXPECT_EQ(w.workspace(), "full");
    EXPECT_TRUE(w.aces_viewer());
    w.apply_deliver_preset("hdr10");
    ASSERT_EQ(w.deliver_choice().source, "aces");
    ASSERT_EQ(w.deliver_choice().codec, "hevc10");
    auto* add = w.findChild<QPushButton*>("tbRender");
    ASSERT_TRUE(add && add->isEnabled());
    add->click();
    auto& queue = w.batch_queue();
    ASSERT_EQ(queue.jobs().size(),1u) << status_of(w).toStdString();
    const auto first = queue.jobs().front();
    EXPECT_FALSE(first.analytic);
    EXPECT_TRUE(QDir::isAbsolutePath(first.render_dir));
    EXPECT_EQ(first.render_dir, w.queue_render_dir());
    EXPECT_EQ(queue.set_render_dir(base + "/renders"),1);
    app::BatchQueue saved(queue.file());
    ASSERT_EQ(saved.jobs().size(),1u);
    EXPECT_FALSE(saved.jobs().front().analytic);
    QString why;
    ASSERT_TRUE(w.batch_start(&why)) << why.toStdString();
    ASSERT_TRUE(wait_for([&]{return !w.batch_runner().running();},180000));
    const auto* done = queue.find(first.id);
    ASSERT_NE(done,nullptr);
    ASSERT_EQ(done->status, "done") << done->error.toStdString();
    const QDir output(done->out);
    const auto files = output.entryList({"*.mp4"}, QDir::Files);
    ASSERT_EQ(files.size(), 1);
    auto probe = rudra::find_executable("ffprobe");
    ASSERT_TRUE(probe);
    const auto result = rudra::run_process({probe->string(), "-v", "error", "-count_frames",
        "-show_entries", "stream=codec_name,color_transfer,color_primaries,color_space,nb_read_frames",
        "-of", "json", output.filePath(files.front()).toStdString()});
    ASSERT_TRUE(result && result->exit_code == 0);
    const auto streams = QJsonDocument::fromJson(QByteArray::fromStdString(result->out)).object()["streams"].toArray();
    ASSERT_EQ(streams.size(), 2) << result->out;
    const auto video = streams.at(0).toObject();
    EXPECT_EQ(video["nb_read_frames"].toString(), "48");
    EXPECT_EQ(video["codec_name"].toString(), "hevc");
    EXPECT_EQ(video["color_transfer"].toString(), "smpte2084");
    EXPECT_EQ(video["color_primaries"].toString(), "bt2020");
    EXPECT_EQ(video["color_space"].toString(), "bt2020nc");
    EXPECT_EQ(streams.at(1).toObject()["codec_name"].toString(), "aac");
}

// 1.5.2 (Ahmed, 27 Dec 2026): Rec.709 and sRGB shots start on the analytic route whatever Deliver was left on; the saved
// choice stays for ACES shots. A shot added to the queue without being opened follows the same rule and renders.
TEST(AppSecondAudit, AShotThatIsNotAcesStartsOnTheAnalyticRoute) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode";
#else
    QSettings().clear();
    const auto root = fresh_dir("route-start");
    std::filesystem::create_directories(root);
    for (const char* n : {"a one.png", "b.png", "c.png"}) {
        QImage img(32, 18, QImage::Format_RGB888);
        img.fill(QColor(250, 200, 120));
        ASSERT_TRUE(img.save(QString::fromStdString((root / n).string())));
    }
    const QString a = QString::fromStdString((root / "a one.png").string()), b = QString::fromStdString((root / "b.png").string());
    app::MainWindow w(false);
    w.set_deliver("source", "aces");   // left on Learned by the last job
    const auto open = [&](const QString& p) {
        w.run("close");
        w.open_source(p, false);
        return wait_for([&] { return w.frame_count() == 1u; });
    };
    for (const char* curve : {"source-bt1886_shoulder", "source-clip"}) {
        w.run(curve);
        ASSERT_TRUE(open(a));
        EXPECT_EQ(w.deliver_choice().source, "analytic") << curve;
    }
    EXPECT_EQ(QSettings().value("deliver/source").toString(), "aces");   // not saved over
    w.set_deliver("source", "aces");                                     // chosen for this shot
    EXPECT_EQ(w.deliver_choice().source, "aces");
    ASSERT_TRUE(open(b));
    EXPECT_EQ(w.deliver_choice().source, "analytic");                    // not for the next
    w.run("source-aces");
    EXPECT_EQ(w.deliver_choice().source, "aces");
    ASSERT_TRUE(open(QString::fromStdString((root / "c.png").string())));   // (a and b bring their own Source back)
    EXPECT_EQ(w.deliver_choice().source, "aces");
    // The queue, from Media, nothing open.
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString((root / "out").string()));
    std::vector<QString> old;
    for (const auto& j : w.batch_queue().jobs()) old.push_back(j.id);
    w.batch_queue().remove(old);
    ASSERT_EQ(w.batch_add_media({b}), 1);
    EXPECT_FALSE(w.batch_queue().jobs().back().analytic);                // an ACES source: Learned, as before
    w.batch_queue().remove({w.batch_queue().jobs().back().id});
    w.run("source-bt1886_shoulder");
    w.run("close");
    ASSERT_EQ(w.batch_add_media({a}), 1);
    const QString id = w.batch_queue().jobs().back().id;
    EXPECT_TRUE(w.batch_queue().find(id)->analytic);
    EXPECT_TRUE(w.batch_queue().find(id)->request.contains("bt1886_shoulder"));
    QString why;
    ASSERT_TRUE(w.batch_runner().start(&why)) << why.toStdString();
    ASSERT_TRUE(wait_for([&] { return !w.batch_runner().running(); }, 60000));
    EXPECT_EQ(w.batch_queue().find(id)->status, "done") << w.batch_queue().find(id)->error.toStdString();
    w.batch_queue().remove({id});
    QSettings().clear();
#endif
}

// 1.5.2, from the review of the pull request: what belongs to the open shot, or to Deliver as it is later, stays out of a
// shot that is queued without being opened.
TEST(AppSecondAudit, AShotQueuedUnopenedKeepsItsOwnSettings) {
    QSettings().clear();
    app::MainWindow w(false);
    std::vector<QString> old;
    for (const auto& j : w.batch_queue().jobs()) old.push_back(j.id);
    w.batch_queue().remove(old);
    w.session().set_clip_peak(0.5, 0.5, 4000);
    ASSERT_EQ(w.master_request().clip_peaks.size(), 1u);
    app::BatchShot s;
    s.kind = "sequence";
    s.sources = {"a.0001.png", "a.0002.png"};
    s.title = "a";
    app::DeliverChoice asked = w.deliver_choice();
    asked.size = "hd";
    w.set_deliver("size", "uhd");   // changed while the folder was read
    const auto ids = w.batch_queue().add({s}, asked, "out", 1001, {});
    ASSERT_EQ(ids.size(), 1u);
    w.route_queued_clips(ids);
    const app::BatchJob* j = w.batch_queue().find(ids[0]);
    ASSERT_NE(j, nullptr);
    EXPECT_TRUE(j->analytic);
    const auto request = master_request_from_json(j->request.toStdString());
    ASSERT_TRUE(request);
    EXPECT_TRUE(request->clip_peaks.empty());
    EXPECT_EQ(request->output_size, "hd");
    w.batch_queue().remove(ids);
    QSettings().clear();
}

TEST(AppSecondAudit, AMoviesHeaderIsReadWithoutItsPackets) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    const auto root = fresh_dir("movie-header");
    std::filesystem::create_directories(root);
    const auto make = [&](const char* name, const std::string& tags) {
        const auto f = root / name;
        EXPECT_EQ(std::system(("ffmpeg -v error -y -f lavfi -i testsrc2=s=64x36:r=24:d=0.25 -pix_fmt yuv420p -c:v libx264 " + tags +
                               " \"" + f.string() + "\"").c_str()), 0);
        return f;
    };
    const auto plain = app::movie_header(make("plain.mp4", ""));
    ASSERT_TRUE(plain);
    EXPECT_TRUE(is_lossy_video(plain->codec_name, plain->pix_fmt));
    VideoArgs input;
    EXPECT_FALSE(app::assume_movie_input(*plain, input).isEmpty());
    EXPECT_EQ(input.input_transfer, "rec709");
    const auto tagged = app::movie_header(make("tagged.mp4", "-color_primaries bt709 -color_trc bt709 -colorspace bt709 -color_range tv"));
    ASSERT_TRUE(tagged);
    VideoArgs kept;
    EXPECT_TRUE(app::assume_movie_input(*tagged, kept).isEmpty());   // it says so itself
    EXPECT_EQ(kept.input_transfer, "auto");
    EXPECT_FALSE(app::movie_header(root / "missing.mp4"));
}

TEST(AppSecondAudit, AMovieQueuedUnopenedRendersOnTheAnalyticRoute) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode";
#endif
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    QSettings().clear();
    const auto root = fresh_dir("route-movie");
    std::filesystem::create_directories(root);
    const QString own = qEnvironmentVariable("RUDRA_ROUTE_MOVIE");   // a real clip, by hand
    const std::string movie = own.isEmpty() ? (root / "my clip.mp4").string() : own.toStdString();
    if (own.isEmpty())
        ASSERT_EQ(std::system(("ffmpeg -v error -y -f lavfi -i testsrc2=s=64x36:r=24:d=0.25 -pix_fmt yuv420p -c:v libx264 \"" + movie + "\"").c_str()), 0);
    app::MainWindow w(false);
    w.findChild<QLineEdit*>("renderDir")->setText(QString::fromStdString((root / "out").string()));
    std::vector<QString> old;
    for (const auto& j : w.batch_queue().jobs()) old.push_back(j.id);
    w.batch_queue().remove(old);
    for (const char* output : {"sequence", "movie"}) {
        w.set_deliver("source", "aces");
        w.set_deliver("output", output);
        ASSERT_EQ(w.batch_add_media({QString::fromStdString(movie)}), 1);
        const QString id = w.batch_queue().jobs().back().id;
        EXPECT_TRUE(w.batch_queue().find(id)->analytic);
        // Its codec is read when it renders, not while it is added (that held the window for a folder of movies).
        EXPECT_TRUE(w.batch_queue().find(id)->request.contains("codec_unread"));
        QString why;
        ASSERT_TRUE(w.batch_runner().start(&why)) << why.toStdString();
        ASSERT_TRUE(wait_for([&] { return !w.batch_runner().running(); }, 300000));
        const app::BatchJob* j = w.batch_queue().find(id);
        EXPECT_EQ(j->status, "done") << output << ": " << j->error.toStdString();
        EXPECT_TRUE(QFileInfo(j->out).isFile() || !QDir(j->out).entryList(QDir::Files).isEmpty()) << output;
        w.batch_queue().remove({id});
    }
    QSettings().clear();
}

TEST(AppSecondAudit, BatchRendersTheAnalyticRouteWithoutTheModel) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode";
#else
    const auto root = fresh_dir("batch-analytic");
    const auto shot = root / "shot";
    std::filesystem::create_directories(shot);
    for (int i = 0; i < 3; ++i) {   // three frames with a blown highlight, so the fill has work
        QImage img(32, 18, QImage::Format_RGB888);
        img.fill(QColor(60 + 20 * i, 70, 80));
        for (int y = 4; y < 10; ++y)
            for (int x = 10; x < 20; ++x) img.setPixelColor(x, y, QColor(255, 255, 255));
        ASSERT_TRUE(img.save(QString::fromStdString((shot / ("f_" + std::to_string(i + 1) + ".png")).string())));
    }
    app::MainWindow w(false);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    w.open_source(QString::fromStdString(shot.string()), true);
    ASSERT_TRUE(wait_for([&] { return w.frames().size() == 3; }));
    w.set_deliver("source", "analytic");
    w.set_deliver("output", "sequence");
    w.findChild<QLineEdit*>("renderName")->setText("plate");
    const QString out = QString::fromStdString((root / "renders").string());
    QSettings().setValue("batch/renderDir", out);
    for (const auto& j : w.batch_queue().jobs()) w.batch_queue().remove({j.id});
    QString why;
    ASSERT_TRUE(w.batch_add_current(&why)) << why.toStdString();
    const app::BatchJob job = w.batch_queue().jobs().back();
    EXPECT_TRUE(job.analytic);
    EXPECT_TRUE(job.request.contains("\"source_curve\"")) << job.request.toStdString();
    // It survives the queue file, and it needs no model to start.
    app::BatchQueue again(w.batch_queue().file());
    EXPECT_TRUE(again.jobs().back().analytic);
    EXPECT_EQ(again.jobs().back().request, job.request);
    {   // the Batch board: Before it starts, and the row's output picker
        app::BatchPage* page = w.batch_page();
        page->refresh();
        EXPECT_EQ(page->findChild<QLabel*>("batchBeforeShots")->text(), "1");
        EXPECT_EQ(page->findChild<QLabel*>("batchBeforeFrames")->text(), "3");
        EXPECT_EQ(page->findChild<QLabel*>("batchBeforeExr")->text(), "1");
        EXPECT_EQ(page->findChild<QLabel*>("batchBeforeMovies")->text(), "0");
        {   // 1.5.2: a chosen shot's settings fit the panel (the preset list was wider than it)
            auto* list = page->findChild<QTreeWidget*>("batchList");
            list->clearSelection();
            list->setCurrentItem(list->topLevelItem(0));
            list->topLevelItem(0)->setSelected(true);
            QCoreApplication::processEvents();
            auto* inner = page->findChild<QWidget*>("batchPanelInner");
            EXPECT_LE(inner->minimumSizeHint().width(), page->findChild<QWidget*>("batchPanel")->width());
        }
        auto* pick = page->findChild<QComboBox*>("batchRowOutput");
        ASSERT_NE(pick, nullptr);
        EXPECT_EQ(pick->count(), 4);   // a sequence of stills on the analytic route: its EXR, and (A2, 10 Dec) the movies
        EXPECT_TRUE(pick->currentText().startsWith("ACES 2065-1 EXR")) << pick->currentText().toStdString();
        // A movie on the analytic route is offered HDR10, HLG and ProRes too, HDR10 as the export's hdr10.
        app::BatchJob movie = job;
        movie.shot.kind = "movie";
        const auto outs = app::batch_row_outputs(movie);
        ASSERT_EQ(outs.size(), 4u);
        EXPECT_EQ(app::batch_analytic_movie_format(outs[1].choice), "hdr10");
        EXPECT_EQ(app::batch_analytic_movie_format(outs[2].choice), "hlg");
        EXPECT_EQ(app::batch_analytic_movie_format(outs[3].choice), "prores4444");
    }
    auto& r = w.batch_runner();
    EXPECT_TRUE(r.can_run(job));
    ASSERT_TRUE(r.start(&why)) << why.toStdString();
    ASSERT_TRUE(wait_for([&] { return !r.running(); }, 60000));
    const app::BatchJob* done = w.batch_queue().find(job.id);
    ASSERT_NE(done, nullptr);
    EXPECT_EQ(done->status, "done") << done->error.toStdString();
    EXPECT_EQ(done->done, 3);
    std::string listing;
    for (const auto& e : std::filesystem::recursive_directory_iterator(root)) listing += e.path().string() + "\n";
    for (int i = 0; i < 3; ++i) {
        // 1.5 final (the VFX layout): <folder>/<shot>/<shot>.1001.exr, four digits from Deliver's start (1001)
        char num[16];
        std::snprintf(num, sizeof num, "%04d", job.start + i);
        const auto exr = root / "renders" / "plate" / (std::string("plate.") + num + ".exr");
        EXPECT_TRUE(std::filesystem::exists(exr)) << exr << "\n" << listing;
    }
    EXPECT_TRUE(std::filesystem::exists(root / "renders" / "plate" / "plate.qc.html")) << listing;
    EXPECT_EQ(job.start, 1001);
    w.batch_queue().remove({job.id});
    // 1.5.2: a shot named after "001 (10).mp4" renders too, with _ for the space (it failed: "Render name must contain...")
    ASSERT_TRUE(w.batch_add_current(&why)) << why.toStdString();
    const QString spaced = w.batch_queue().jobs().back().id;
    w.batch_queue().rename(spaced, "001 (10)");
    ASSERT_TRUE(r.start(&why)) << why.toStdString();
    ASSERT_TRUE(wait_for([&] { return !r.running(); }, 60000));
    ASSERT_NE(w.batch_queue().find(spaced), nullptr);
    EXPECT_EQ(w.batch_queue().find(spaced)->status, "done") << w.batch_queue().find(spaced)->error.toStdString();
    EXPECT_TRUE(std::filesystem::exists(root / "renders" / "001__10_" / "001__10_.1001.exr"));
    w.batch_queue().remove({spaced});
    QSettings().clear();
    std::filesystem::remove_all(root);
#endif
}

// 10 Dec 2026 (A2): a MOV of an image sequence through Batch on the analytic route. The frames are mastered to
// <shot>/<shot>_frames, then encoded to <shot>/<shot>.mov, as the Export sheet's movie of frames. Batch refused it before.
TEST(AppSecondAudit, BatchMakesAMovieOfAnImageSequenceOnTheAnalyticRoute) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode";
#else
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg and ffprobe are not on PATH";
    auto caps = rudra::probe_ffmpeg();
    if (!caps || !caps->prores_ks) GTEST_SKIP() << "this ffmpeg has no prores_ks";
    const auto root = fresh_dir("batch-analytic-mov");
    const auto shot = root / "shot";
    std::filesystem::create_directories(shot);
    for (int i = 0; i < 4; ++i) {
        QImage img(64, 36, QImage::Format_RGB888);
        img.fill(QColor(40 + 30 * i, 90, 120));
        for (int y = 8; y < 20; ++y)
            for (int x = 20; x < 40; ++x) img.setPixelColor(x, y, QColor(255, 255, 255));
        ASSERT_TRUE(img.save(QString::fromStdString((shot / ("f_" + std::to_string(i + 1) + ".png")).string())));
    }
    app::MainWindow w(false);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    w.open_source(QString::fromStdString(shot.string()), true);
    ASSERT_TRUE(wait_for([&] { return w.frames().size() == 4; }));
    w.set_deliver("source", "analytic");
    w.set_deliver("output", "sequence");
    w.findChild<QLineEdit*>("renderName")->setText("plate");
    QSettings().setValue("batch/renderDir", QString::fromStdString((root / "renders").string()));
    for (const auto& j : w.batch_queue().jobs()) w.batch_queue().remove({j.id});
    QString why;
    ASSERT_TRUE(w.batch_add_current(&why)) << why.toStdString();
    const app::BatchJob added = w.batch_queue().jobs().back();
    ASSERT_TRUE(added.analytic);
    ASSERT_EQ(added.shot.kind, "sequence");
    // The row offers the three movies beside the EXR, as it does for a movie.
    const auto outs = app::batch_row_outputs(added);
    ASSERT_EQ(outs.size(), 4u);
    EXPECT_EQ(app::batch_analytic_movie_format(outs[3].choice), "prores4444");
    w.batch_queue().apply({added.id}, outs[3].choice, QString(), -1, std::nullopt);   // what the row's picker does
    const app::BatchJob job = *w.batch_queue().find(added.id);
    EXPECT_EQ(job.choice.output, "movie");
    auto& r = w.batch_runner();
    ASSERT_TRUE(r.start(&why)) << why.toStdString();
    ASSERT_TRUE(wait_for([&] { return !r.running(); }, 120000));
    const app::BatchJob* done = w.batch_queue().find(job.id);
    ASSERT_NE(done, nullptr);
    std::string listing;
    for (const auto& e : std::filesystem::recursive_directory_iterator(root)) listing += e.path().string() + "\n";
    EXPECT_EQ(done->status, "done") << done->error.toStdString() << "\n" << listing;
    const auto mov = root / "renders" / "plate" / "plate.mov";
    ASSERT_TRUE(std::filesystem::exists(mov)) << listing;
    EXPECT_GT(std::filesystem::file_size(mov), 0u);
    for (int i = 0; i < 4; ++i) {   // the mastered frames stay beside it, in their own folder
        char num[16];
        std::snprintf(num, sizeof num, "%04d", job.start + i);
        EXPECT_TRUE(std::filesystem::exists(root / "renders" / "plate" / "plate_frames" / (std::string("plate.") + num + ".exr")))
            << listing;
    }
    // four frames in the movie, ProRes, tagged PQ BT.2020 as the encoder checks it (ffprobe alone can say "unknown"
    // for a ProRes stream's transfer: the tags are in its frame header and the colr atom)
    QProcess probe;
    probe.start("ffprobe", {"-v", "error", "-count_frames", "-select_streams", "v:0", "-show_entries",
                            "stream=codec_name,nb_read_frames", "-of", "csv=p=0", QString::fromStdString(mov.string())});
    ASSERT_TRUE(probe.waitForFinished(30000));
    const QString info = QString::fromUtf8(probe.readAllStandardOutput()).trimmed();
    EXPECT_TRUE(info.startsWith("prores")) << info.toStdString();
    EXPECT_TRUE(info.endsWith(",4")) << info.toStdString();
    const auto tags = rudra::verify_sequence_tags(mov, "prores4444");
    EXPECT_TRUE(bool(tags)) << (tags ? std::string() : tags.error().message);
    w.batch_queue().remove({job.id});
    QSettings().clear();
    std::filesystem::remove_all(root);
#endif
}

// ---- 1.5 final, board A8 (approved by Ahmed, 5 Dec 2026): Compression QC, live -------------------------------------------

namespace {
// A shot of n frames: even frames blocky in the shadows (scan_test_frame), odd ones a smooth dark ramp.
QImage live_test_frame(int i) {
    if (i % 2 == 0) return scan_test_frame();
    QImage img(64, 32, QImage::Format_RGB888);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            const int c = y >= 24 ? 200 : 20 + x;   // a code a pixel: no edge stands out
            img.setPixel(x, y, qRgb(c, c, c));
        }
    return img;
}
app::LiveSource live_test_source(int n, std::function<QImage(int)> read = live_test_frame) {
    app::LiveSource s;
    s.frames = n;
    s.fps = 25;
    s.read = std::move(read);
    return s;
}
}  // namespace

// Every step-th frame is read, the graph fills one bar a frame, and the end says what it found with Clean offered.
TEST(LiveScan, PlaysThroughTheShotAndFillsTheGraph) {
    QSettings().clear();
    EXPECT_EQ(app::live_step(40), 1);
    EXPECT_EQ(app::live_step(754), 6);
    EXPECT_EQ(app::live_step(1), 1);
    app::LiveScanView v;
    v.resize(1100, 700);
    v.set_fast(true);
    v.start(live_test_source(40), "test.mov");
    EXPECT_TRUE(v.active());
    auto* title = v.findChild<QLabel*>("liveTitle");
    ASSERT_NE(title, nullptr);
    EXPECT_EQ(title->text(), "Analysing\u2026");
    ASSERT_TRUE(v.wait_done(20000));
    EXPECT_EQ(v.measured(), 40);
    EXPECT_EQ(v.expected(), 40);
    ASSERT_EQ(v.series_frames().size(), 40u);
    for (int k = 0; k < 40; ++k) EXPECT_EQ(v.series_frames()[std::size_t(k)], k);
    const app::LiveSample blocky = app::live_measure(scan_test_frame(), 0);
    EXPECT_NEAR(v.series()[0], blocky.share, 1e-9);
    EXPECT_GT(v.series()[0], 0.3);
    EXPECT_LT(v.series()[1], 0.05);
    EXPECT_NEAR(v.average(), (v.series()[0] + v.series()[1]) / 2, 1e-9);
    EXPECT_EQ(v.worst_frame() % 2, 0);
    EXPECT_EQ(title->text(), "Needs a clean");
    EXPECT_TRUE(v.findChild<QLabel*>("liveSay")->text().contains("of shadow blocks are blocky across the shot"))
        << v.findChild<QLabel*>("liveSay")->text().toStdString();
    // One blocky frame in two: one stretch, one event, high, from the first frame to the last blocky one.
    ASSERT_EQ(v.events().size(), 1u);
    EXPECT_TRUE(v.events()[0].high);
    EXPECT_EQ(v.events()[0].first, 0);
    EXPECT_EQ(v.events()[0].last, 38);
    EXPECT_TRUE(v.findChild<QPushButton*>("liveEvent_0")->isVisibleTo(&v));
    EXPECT_TRUE(v.findChild<QPushButton*>("liveEvent_0")->accessibleName().contains("High"));
    EXPECT_EQ(v.findChild<QPushButton*>("liveEvent_0")->findChild<QLabel*>("liveEventBadge")->text(), "1");
    EXPECT_TRUE(v.findChild<QPushButton*>("liveExport")->isEnabled());
    auto* clean = v.findChild<QPushButton*>("liveClean");
    ASSERT_NE(clean, nullptr);
    EXPECT_TRUE(clean->property("ready").toBool());   // blue: more than 10 % blocky
    EXPECT_EQ(v.findChild<QPushButton*>("livePause")->text(), "Done");
    EXPECT_EQ(v.findChild<QProgressBar*>("liveProgress")->value(), 1000);
    // The board's controls are there.
    for (const char* id : {"liveRealtime", "liveFast", "liveRestart", "liveBack", "liveExport", "liveBlocks", "liveView_pic",
                           "liveView_lift", "liveView_heat", "liveView_diff", "liveStrength"})
        EXPECT_NE(v.findChild<QPushButton*>(id), nullptr) << id;
    for (const char* id : {"liveStrength_auto", "liveStrength_light", "liveStrength_standard", "liveStrength_strong", "liveMotionClean"})
        EXPECT_NE(v.findChild<QAction*>(id), nullptr) << id;
    EXPECT_TRUE(v.findChild<QPushButton*>("liveFast")->isChecked());
    // Clean the shadows asks for the clean.
    int asked = 0;
    v.clean_requested = [&] { ++asked; };
    QTest::mouseClick(clean, Qt::LeftButton);
    EXPECT_EQ(asked, 1);
    QSettings().clear();
}

// Real time paces a measured frame over step / fps seconds; Pause holds it; Start again reads from the first frame.
TEST(LiveScan, RealTimePausesAndStartsAgain) {
    QSettings().clear();
    app::LiveScanView v;
    v.resize(1100, 700);
    v.set_fast(false);
    v.start(live_test_source(250), "test.mov");   // 250 frames at 25 fps: 10 s in real time
    EXPECT_EQ(v.step(), 2);
    QElapsedTimer t;
    t.start();
    ASSERT_TRUE(wait_for([&] { return v.measured() >= 3; }, 10000));
    // a measured frame stands for 2 frames, 80 ms: 3 of them take at least 160 ms
    EXPECT_GE(t.elapsed(), 150);
    EXPECT_FALSE(v.done());
    v.set_paused(true);
    EXPECT_EQ(v.findChild<QPushButton*>("livePause")->text(), "Play");
    const int held = v.measured();
    QTest::qWait(400);
    EXPECT_EQ(v.measured(), held);
    v.set_paused(false);
    ASSERT_TRUE(wait_for([&] { return v.measured() > held; }, 5000));
    QTest::mouseClick(v.findChild<QPushButton*>("liveRestart"), Qt::LeftButton);
    EXPECT_LE(v.measured(), 1);
    EXPECT_FALSE(v.done());
    v.set_fast(true);
    ASSERT_TRUE(v.wait_done(20000));
    EXPECT_EQ(v.measured(), 125);
    EXPECT_EQ(v.series_frames().back(), 248);
    v.stop();
    EXPECT_FALSE(v.active());
    QSettings().clear();
}

// After a clean, the original and the cleaned copy play in step: Before | After, grey bars under the coloured ones.
TEST(LiveScan, AfterACleanBeforeAndAfterPlayInStep) {
    QSettings().clear();
    app::LiveScanView v;
    v.resize(1100, 700);
    v.set_fast(true);
    auto smooth = [](int i) { return live_test_frame(2 * i + 1); };
    v.start_compare(live_test_source(30, [](int) { return scan_test_frame(); }), live_test_source(30, smooth), "test.mov", "Standard");
    EXPECT_TRUE(v.comparing());
    ASSERT_TRUE(v.wait_done(20000));
    ASSERT_EQ(v.series().size(), 30u);
    ASSERT_EQ(v.before_series().size(), 30u);
    EXPECT_GT(v.before_series()[0], 0.3);
    EXPECT_LT(v.series()[0], 0.05);
    EXPECT_GT(v.before_average(), v.average());
    EXPECT_EQ(v.findChild<QLabel*>("liveTitle")->text(), "Shadows cleaned");
    EXPECT_TRUE(v.findChild<QLabel*>("liveSay")->text().startsWith("Blocky shadow blocks fell from"));
    // The Difference view is there after a clean, and the scope has both sets of bars.
    EXPECT_TRUE(v.findChild<QPushButton*>("liveView_diff")->isEnabled());
    v.set_view(app::LiveScanView::View::Difference);
    EXPECT_EQ(v.view(), app::LiveScanView::View::Difference);
    EXPECT_TRUE(v.findChild<QLabel*>("liveScopeNote", Qt::FindChildrenRecursively) != nullptr);
    v.set_view(app::LiveScanView::View::Lifted);
    auto* before = v.findChild<QPushButton*>("liveSideBefore");
    ASSERT_NE(before, nullptr);
    EXPECT_TRUE(before->isVisible());
    EXPECT_TRUE(v.showing_after());
    QTest::mouseClick(before, Qt::LeftButton);
    EXPECT_FALSE(v.showing_after());
    EXPECT_EQ(v.current_codes().size(), QSize(64, 32));
    // The frame on screen is the original's: blocky.
    EXPECT_GT(app::live_measure(v.current_codes(), 0).share, 0.3);
    auto* done = v.findChild<QPushButton*>("liveClean");
    EXPECT_EQ(done->text(), "Done");
    int closed = 0;
    v.closed = [&] { ++closed; };
    QTest::mouseClick(done, Qt::LeftButton);
    EXPECT_EQ(closed, 1);
    EXPECT_FALSE(v.active());
    QSettings().clear();
}

// The views, Blocks and the lift; each frame's blocks build from the darkest tones up; an event clicked stays on screen;
// the QC report has the verdict, the events and every frame read.
TEST(LiveScan, ViewsToneBuildEventsAndTheReport) {
    QSettings().clear();
    app::LiveScanView v;
    v.resize(1400, 860);
    v.show();
    v.set_fast(false);
    // 60 frames: 10-49 blocky (one event), the rest the smooth ramp.
    v.start(live_test_source(60, [](int i) { return i >= 10 && i < 50 ? scan_test_frame() : live_test_frame(1); }), "event.mov");
    EXPECT_EQ(v.view(), app::LiveScanView::View::Lifted);   // the board's default: lifted, the blocks over it
    EXPECT_TRUE(v.blocks());
    EXPECT_FALSE(v.findChild<QPushButton*>("liveView_diff")->isEnabled());   // only after a clean
    v.set_view(app::LiveScanView::View::Difference);
    EXPECT_EQ(v.view(), app::LiveScanView::View::Lifted);
    // The tones build up through a frame's time on screen (real time: 40 ms a frame here, at least 80 ms).
    ASSERT_TRUE(wait_for([&] { return v.measured() >= 1; }, 5000));
    std::set<int> tones;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 400) {
        tones.insert(v.tone());
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    EXPECT_GE(tones.size(), 3u);
    EXPECT_TRUE(tones.count(0));
    // Lift: +2 to +4 stops.
    EXPECT_EQ(v.lift_ev(), 3);
    QTest::mouseClick(v.findChild<QPushButton*>("liveLiftUp"), Qt::LeftButton);
    EXPECT_EQ(v.lift_ev(), 4);
    EXPECT_FALSE(v.findChild<QPushButton*>("liveLiftUp")->isEnabled());
    v.set_lift_ev(1);
    EXPECT_EQ(v.lift_ev(), 2);
    v.set_lift_ev(3);
    QTest::mouseClick(v.findChild<QPushButton*>("liveBlocks"), Qt::LeftButton);
    EXPECT_FALSE(v.blocks());
    QTest::keyClick(&v, Qt::Key_B);
    EXPECT_TRUE(v.blocks());
    QTest::keyClick(&v, Qt::Key_3);
    EXPECT_EQ(v.view(), app::LiveScanView::View::Heat);
    EXPECT_FALSE(v.findChild<QWidget*>("liveLiftUp")->isVisibleTo(&v));   // the lift is for the Lifted view
    QTest::keyClick(&v, Qt::Key_2);
    v.set_fast(true);
    ASSERT_TRUE(v.wait_done(20000));
    EXPECT_EQ(v.tone(), app::kLiveTones - 1);
    ASSERT_EQ(v.events().size(), 1u);
    EXPECT_EQ(v.events()[0].first, 10);
    EXPECT_EQ(v.events()[0].last, 49);
    EXPECT_TRUE(v.events()[0].high);
    // At the end the worst event is on screen; clicking it stays, clicking again lets go.
    EXPECT_EQ(v.focused_event(), 0);
    EXPECT_GE(v.current_frame(), 10);
    EXPECT_LE(v.current_frame(), 49);
    QTest::mouseClick(v.findChild<QPushButton*>("liveEvent_0"), Qt::LeftButton);
    EXPECT_EQ(v.focused_event(), 0);
    // The bands: the blocky frames' blocks sit in the darkest tones.
    ASSERT_EQ(v.band_series().size(), 60u);
    double dark = -1;
    for (double b : v.band_series()[20]) dark = std::max(dark, b);
    EXPECT_GT(dark, 0.3);
    // The report.
    const QString csv = v.report_text();
    EXPECT_TRUE(csv.startsWith("RUDRA compression QC report"));
    EXPECT_TRUE(csv.contains("Verdict,\"Needs a clean\"")) << csv.left(600).toStdString();
    EXPECT_TRUE(csv.contains("\n1,00:00:00:10,00:00:01:24,11,50,"));
    EXPECT_EQ(csv.count(QRegularExpression("\\n\\d+,\\d\\d:\\d\\d:\\d\\d:\\d\\d,[0-9.]*,")), 60);
    const auto path = std::filesystem::temp_directory_path() / ("rudra-live-report-" + std::to_string(QCoreApplication::applicationPid()) + ".csv");
    v.pick_report_path = [&] { return QString::fromStdString(path.string()); };
    QTest::mouseClick(v.findChild<QPushButton*>("liveExport"), Qt::LeftButton);
    QFile f(QString::fromStdString(path.string()));
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    // Windows writes the file with CRLF line ends (opened as text), as a spreadsheet there expects.
    EXPECT_EQ(QString::fromUtf8(f.readAll()).remove(QLatin1Char('\r')), csv);
    f.close();
    std::filesystem::remove(path);
    EXPECT_EQ(app::live_timecode(90000 + 192, 25), "01:00:07:17");
    QSettings().clear();
}

// A movie is read through one ffmpeg, every step-th frame, at 8 bits as the one-frame check reads it.
TEST(LiveScan, AMovieIsReadEveryStepthFrameLikeTheOneFrameCheck) {
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg is not on PATH";
    QSettings().clear();
    const auto dir = std::filesystem::temp_directory_path() / ("rudra-live-scan-" + std::to_string(QCoreApplication::applicationPid()));
    std::filesystem::create_directories(dir);
    const auto movie = dir / "dark.mp4";
    // A dark, noisy, starved encode: the codec's blocks show in the shadows.
    auto r = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                                 "noise=alls=40:allf=t,format=yuv420p", "-f", "lavfi", "-i", "color=c=0x101010:s=320x192:d=2.6:r=25",
                                 "-filter_complex", "[1:v][0:v]scale2ref[a][b];[a][b]blend=all_mode=addition:all_opacity=0.35,format=yuv420p",
                                 "-frames:v", "65", "-c:v", "libx264", "-crf", "40", (dir / "dark.mp4").string()});
    if (!r || r->exit_code != 0 || !std::filesystem::exists(movie)) {
        // the simplest starved encode instead
        r = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=320x192:r=25,eq=brightness=-0.4",
                                "-frames:v", "65", "-c:v", "libx264", "-crf", "45", "-pix_fmt", "yuv420p", movie.string()});
    }
    ASSERT_TRUE(r && r->exit_code == 0 && std::filesystem::exists(movie));
    app::LiveScanView v;
    v.resize(1100, 700);
    v.set_fast(true);
    app::LiveSource s;
    s.movie = movie;
    s.frames = 65;
    s.fps = 25;
    v.start(s, "dark.mp4");
    ASSERT_TRUE(v.wait_done(60000)) << v.error().toStdString();
    EXPECT_TRUE(v.error().isEmpty()) << v.error().toStdString();
    EXPECT_EQ(v.measured(), 65);
    // Frame 30 through the pipe measures as frame 30 decoded on its own to an 8-bit PNG.
    const auto png = dir / "f30.png";
    auto x = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-i", movie.string(), "-vf", "select=eq(n\\,30)", "-fps_mode",
                                 "passthrough", "-frames:v", "1", png.string()});
    ASSERT_TRUE(x && x->exit_code == 0);
    const QImage one(QString::fromStdString(png.string()));
    ASSERT_FALSE(one.isNull());
    const auto m = app::live_measure(one.convertToFormat(QImage::Format_RGB888), 30);
    EXPECT_NEAR(v.series()[30], m.share, 1e-9);
    // The codec's keyframes come from the packets' flags: the first frame is one.
    ASSERT_FALSE(v.keyframes().empty());
    EXPECT_EQ(v.keyframes().front(), 0);
    EXPECT_TRUE(v.info().startsWith("H.264 \u00b7 4:2:0 8-bit")) << v.info().toStdString();
    std::filesystem::remove_all(dir);
    QSettings().clear();
}

// Check compression opens the live check for a shot of more than one frame; Inspect this frame opens the one-frame check
// on the frame on screen, and its Close comes back to the live check; Esc goes back to the picture.
TEST(LiveScan, CheckCompressionPlaysTheShotLive) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode";   // its frames are PNG files
#else
    QSettings().clear();
    QSettings().setValue("pixelScan/live", true);
    const auto dir = std::filesystem::temp_directory_path() / ("rudra-live-shot-" + std::to_string(QCoreApplication::applicationPid()));
    std::filesystem::create_directories(dir);
    std::vector<std::filesystem::path> files;
    for (int i = 0; i < 12; ++i) {
        const auto f = dir / QStringLiteral("shot.%1.png").arg(1001 + i, 4, 10, QLatin1Char('0')).toStdString();
        live_test_frame(i).scaled(128, 64).save(QString::fromStdString(f.string()));
        files.push_back(f);
    }
    {
        app::MainWindow w(false);
        w.resize(1440, 900);
        w.show();
        w.add_files(files);
        ASSERT_GE(w.frames().size(), 2u);
        ASSERT_TRUE(wait_for([&] { return w.frame_sdr() != nullptr; }, 20000));
        auto* stack = w.findChild<QStackedWidget*>("viewerStack");
        auto* live = static_cast<app::LiveScanView*>(w.findChild<QWidget*>("liveScan"));
        auto* scan = static_cast<app::PixelScanView*>(w.findChild<QWidget*>("pixelScan"));
        ASSERT_NE(live, nullptr);
        live->set_fast(true);
        w.check_compression_visual();
        EXPECT_EQ(stack->currentWidget(), live);
        EXPECT_TRUE(live->active());
        // A focus mode: the library, the inspector and the transport step aside while it shows.
        auto* transport = w.findChild<QWidget*>("transport");
        auto* rail = w.findChild<QWidget*>("railRight");
        ASSERT_NE(transport, nullptr);
        ASSERT_NE(rail, nullptr);
        EXPECT_FALSE(transport->isVisible());
        EXPECT_FALSE(rail->isVisible());
        ASSERT_TRUE(live->wait_done(20000));
        EXPECT_EQ(live->measured(), int(w.frames().size()));
        EXPECT_GT(live->width(), 400);
        // The magnifier, on the picture's bottom right, opens the one-frame check on the frame on screen.
        const QRectF pr = live->picture_rect();
        EXPECT_GT(pr.width(), 150);
        QTest::mouseClick(live, Qt::LeftButton, {}, (pr.bottomRight() - QPointF(40, 40)).toPoint());
        EXPECT_EQ(stack->currentWidget(), scan);
        EXPECT_TRUE(scan->active());
        w.close_pixel_scan();
        EXPECT_EQ(stack->currentWidget(), live);
        QTest::keyClick(live, Qt::Key_Escape);
        EXPECT_FALSE(live->active());
        EXPECT_NE(stack->currentWidget(), live);
        EXPECT_TRUE(transport->isVisible());   // back as they were
        EXPECT_TRUE(rail->isVisible());
        // pixelScan/live off: the one-frame check, as before.
        QSettings().setValue("pixelScan/live", false);
        w.check_compression_visual();
        EXPECT_EQ(stack->currentWidget(), scan);
        w.close_pixel_scan();
    }
    std::filesystem::remove_all(dir);
    QSettings().clear();
#endif
}

// When the cleaned copy is the shot, Check compression plays the original and the copy in step: Before | After.
TEST(LiveScan, TheCleanedCopyPlaysAgainstItsOriginal) {
#ifndef RUDRA_HAVE_STILL_DECODE
    GTEST_SKIP() << "no still decode";   // the movie opens through it (open_source)
#else
    if (!have_ffmpeg()) GTEST_SKIP() << "ffmpeg is not on PATH";
    QSettings().clear();
    QSettings().setValue("pixelScan/live", true);
    const auto dir = std::filesystem::temp_directory_path() / ("rudra-live-clean-" + std::to_string(QCoreApplication::applicationPid()));
    std::filesystem::create_directories(dir);
    const auto orig = dir / "starved.mp4", copy = dir / "starved_clean.mkv";
    auto r = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=320x192:r=25,eq=brightness=-0.4",
                                 "-frames:v", "30", "-c:v", "libx264", "-crf", "45", "-pix_fmt", "yuv420p", orig.string()});
    ASSERT_TRUE(r && r->exit_code == 0);
    // A stand-in for the clean: the same frames smoothed, 10-bit FFV1, as the app's cleaned copies are.
    r = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-i", orig.string(), "-vf", "gblur=sigma=6", "-c:v", "ffv1",
                            "-pix_fmt", "yuv420p10le", copy.string()});
    ASSERT_TRUE(r && r->exit_code == 0);
    app::CleanSidecar side;
    side.original = QString::fromStdString(orig.string());
    side.filter = "gblur";
    side.shadows = app::ShadowClean::Standard;
    side.frames = 30;
    ASSERT_TRUE(app::write_clean_sidecar(QString::fromStdString(copy.string()), side));
    {
        Window win("full");
        auto& w = win.w;
        w.open_media(QString::fromStdString(copy.string()));
        ASSERT_TRUE(wait_for([&] { return w.frame_sdr() != nullptr && w.frames().size() == 30; }, 30000));
        auto* live = static_cast<app::LiveScanView*>(w.findChild<QWidget*>("liveScan"));
        ASSERT_NE(live, nullptr);
        live->set_fast(true);
        w.check_compression_visual();
        EXPECT_TRUE(live->active());
        EXPECT_TRUE(live->comparing());
        ASSERT_TRUE(live->wait_done(60000)) << live->error().toStdString();
        EXPECT_EQ(live->measured(), 30);
        EXPECT_GT(live->before_average(), live->average());
        EXPECT_EQ(live->findChild<QLabel*>("liveTitle")->text(), "Shadows cleaned");
        live->closed();
    }
    std::filesystem::remove_all(dir);
    QSettings().clear();
#endif
}

// 6 Dec 2026 (Ahmed: "I can't tick it"): the Reflection card answers clicks with no shot and with one.
TEST(AppReflection, FullRemovalOptsInAndUndoesInOneStep) {
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    auto* on = w.findChild<QCheckBox*>("reflOn");
    auto* full = w.findChild<QCheckBox*>("reflFullRemoval");
    ASSERT_TRUE(on && full);
    EXPECT_FALSE(full->isChecked());
    EXPECT_FALSE(full->isEnabled());
    on->click();
    ASSERT_TRUE(full->isEnabled());
    full->click();
    EXPECT_TRUE(w.session().grade.reflection.full_removal);
    EXPECT_TRUE(w.master_request().reflection.full_removal);
    EXPECT_DOUBLE_EQ(w.session().grade.reflection.amount, 0.0);
    w.session().undo();
    EXPECT_FALSE(w.session().grade.reflection.full_removal);
    EXPECT_DOUBLE_EQ(w.session().grade.reflection.amount, 1.0);
}

TEST(AppReflection, TheWindowTicksAndItsControlsWake) {
    QSettings().clear();   // Exercise the initial 100% setting even after another test saved a grade.
    Window win("full");
    auto& w = win.w;
    auto* on = w.findChild<QCheckBox*>("reflOn");
    ASSERT_NE(on, nullptr);
    on->window()->show();
    EXPECT_TRUE(on->isEnabled());
    EXPECT_TRUE(on->isVisibleTo(on->window()));
    QTest::mouseClick(on, Qt::LeftButton, {}, QPoint(on->width() / 2, on->height() / 2));
    EXPECT_TRUE(w.session().grade.reflection.enabled);
    EXPECT_TRUE(on->isChecked());
    auto* x = w.findChild<QDoubleSpinBox*>("reflCx");
    if (x) { EXPECT_TRUE(x->isEnabled()); }
    if (auto* c = w.findChild<QWidget*>("recReflectionCard")) {
        w.resize(2000, 1250); w.show(); QApplication::processEvents();
        if (qEnvironmentVariableIsSet("RUDRA_GRAB_REFL")) c->grab().save(qEnvironmentVariable("RUDRA_GRAB_REFL"));
        EXPECT_LE(c->width(), c->parentWidget()->width());   // the card fits the inspector (Draw was cut off)
        const auto status = c->findChild<QLabel*>("reflStatus")->text();
        EXPECT_NE(status.indexOf("At 100 %"), -1) << status.toStdString();
    }
}

#ifdef RUDRA_HAVE_STILL_DECODE
TEST(AppReflection, TracksMovieFromAnUnkeyedWindow) {
    if (!find_executable("ffmpeg") || !find_executable("ffprobe")) GTEST_SKIP() << "no ffmpeg";
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    const auto dir = fresh_dir("reflection-movie");
    std::filesystem::create_directories(dir);
    const auto clip = dir / "pan.mp4";
    const auto made = rudra::run_process({"ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
        "nullsrc=size=384x192:rate=24,geq=lum=random(1)*220+16:cb=128:cr=128,trim=end_frame=1,loop=loop=7:size=1:start=0,crop=320:192:2*n:0",
        "-frames:v", "8", "-c:v", "libx264", "-crf", "12", "-colorspace", "bt709", "-color_trc", "bt709",
        "-color_primaries", "bt709", clip.string()});
    ASSERT_TRUE(made && made->exit_code == 0);
    w.open_source(QString::fromStdString(clip.string()));
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0 && w.frame_count() == 8; }, 30000));
    ReflectionState r;
    r.enabled = true;
    r.amount = 0.4;
    w.session().set_reflection(r);
    auto* button = w.findChild<QPushButton*>("reflTrackForward");
    ASSERT_TRUE(button && button->isEnabled());
    button->click();
    ASSERT_TRUE(wait_for([&] { return !w.findChild<QProgressDialog*>("reflTrackProgress"); }, 30000));
    const auto& keys = w.session().grade.reflection.keys;
    ASSERT_EQ(keys.size(), 8u) << w.log_panel()->plain_text().toStdString();
    EXPECT_NEAR(keys.back().window.cx*320, 146, 0.5);
    EXPECT_DOUBLE_EQ(keys.back().amount, 0.4);
    w.session().undo();
    w.run("last");
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 7; }, 30000));
    auto* back = w.findChild<QPushButton*>("reflTrackBack");
    ASSERT_TRUE(back && back->isEnabled());
    back->click();
    ASSERT_TRUE(wait_for([&] { return !w.findChild<QProgressDialog*>("reflTrackProgress"); }, 30000));
    const auto reversed = w.session().grade.reflection.keys;
    ASSERT_EQ(reversed.size(), 8u);
    EXPECT_NEAR(reversed.front().window.cx*320, 174, 0.5);
}

TEST(AppReflection, TracksFreeWindowBothWaysAndKeepsManualKeys) {
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    const auto dir = fresh_dir("reflection-follow");
    std::filesystem::create_directories(dir);
    for (int f = 0; f < 7; ++f) {
        QImage im(256, 144, QImage::Format_RGB888);
        for (int y = 0; y < im.height(); ++y) for (int x = 0; x < im.width(); ++x) {
            unsigned n = unsigned(x - 2*f + 997*y) * 2654435761u;
            n ^= n >> 16;
            const int v = int(n * 2246822519u >> 24);
            im.setPixelColor(x, y, QColor(v, v, v));
        }
        ASSERT_TRUE(im.save(QString::fromStdString((dir / ("glass_" + std::to_string(1000+f) + ".png")).string())));
    }
    w.open_source(QString::fromStdString(dir.string()), true);
    ASSERT_TRUE(wait_for([&] { return w.frames().size() == 7 && w.presented_index() == 0; }, 30000));
    w.timeline()->seek(0.5);
    w.timeline()->released();
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 3; }, 30000));
    ReflectionState r;
    r.enabled = true;
    r.window.ellipse = false;
    r.window.free = true;
    r.window.smooth = false;
    r.window.points = {{-0.5f,-0.5f},{0.5f,-0.5f},{0.5f,0.5f},{-0.5f,0.5f}};
    r.keys = {{3, r.window, 0.3}, {6, r.window, 0.9}};
    r.keys.back().window.cx = 0.65f;
    w.session().set_reflection(r);
    auto* forward = w.findChild<QPushButton*>("reflTrackForward");
    auto* backward = w.findChild<QPushButton*>("reflTrackBack");
    ASSERT_TRUE(forward && backward && forward->isEnabled() && backward->isEnabled());
    auto done = [&] { return !w.findChild<QProgressDialog*>("reflTrackProgress"); };
    forward->click();
    auto* dialog = w.findChild<QProgressDialog*>("reflTrackProgress");
    ASSERT_TRUE(dialog);
    dialog->close();
    ASSERT_TRUE(wait_for(done, 30000));
    EXPECT_EQ(w.session().grade.reflection, r);
    forward->click();
    ASSERT_TRUE(wait_for(done, 30000));
    const auto first = w.session().grade.reflection;
    ASSERT_EQ(first.keys.size(), 4u) << w.log_panel()->plain_text().toStdString();
    EXPECT_EQ(first.keys.back(), r.keys.back());
    EXPECT_NEAR(first.keys[2].amount, 0.7, 1e-6);
    backward->click();
    ASSERT_TRUE(wait_for(done, 30000));
    const auto tracked = w.session().grade.reflection;
    ASSERT_EQ(tracked.keys.size(), 7u);
    auto request = w.master_request();
    for (int f = 0; f < 6; ++f) {
        request.reflection.frame = f;
        const auto mask = reflection_at_frame(request.reflection).window;
        EXPECT_NEAR(mask.cx*256, 128+2*(f-3), 0.25);
        EXPECT_NEAR(reflection_point_px(mask, 0, 256, 144)[0], 76.8+2*(f-3), 0.25);
    }
    Project project;
    project.grade.reflection = tracked;
    const auto path = dir / "tracking.rudra";
    auto loaded = parse_project(project_json(project, path), path);
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->grade.reflection, tracked);
    // Drag inside the free outline in Edit points. All vertices translate together.
    w.set_reflection_editing(true);
    ASSERT_TRUE(w.reflection_drag(128, 72, 128, 72));
    ASSERT_TRUE(w.reflection_drag(128, 72, 137, 76));
    ASSERT_TRUE(w.reflection_drag_end());
    w.set_reflection_editing(false);
    const auto moved = w.session().grade.reflection.keys.at(3).window;
    EXPECT_EQ(moved.points, tracked.keys[3].window.points);
    EXPECT_NEAR(moved.cx*256, 137, 0.01);
    EXPECT_NEAR(moved.cy*144, 76, 0.01);
    w.session().undo();
    EXPECT_EQ(w.session().grade.reflection, tracked);
    w.session().undo();
    EXPECT_EQ(w.session().grade.reflection, first);
    w.session().undo();
    EXPECT_EQ(w.session().grade.reflection, r);
}

// 1.5 (10 Dec 2026, Ahmed: keyframes for the Reflection window and Reflection): Add key keeps the window here; once the
// shot has keys a change on another frame is a key there; between keys the card shows the window moving; the timeline
// shows the keys; the masters carry them; Remove and Clear put the shot back to one window without a jump.
TEST(AppReflection, KeysMoveTheWindowThroughTheShot) {
    QSettings().clear();
    Window win("full");
    auto& w = win.w;
    const auto dir = std::filesystem::temp_directory_path() / "rudra-reflection-keys-app";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    for (int i = 0; i < 5; ++i) {
        QImage im(64, 36, QImage::Format_RGB888);
        im.fill(QColor(90 + 10 * i, 100, 110));
        ASSERT_TRUE(im.save(QString::fromStdString((dir / ("glass_" + std::to_string(1000 + i) + ".png")).string())));
    }
    w.open_source(QString::fromStdString(dir.string()), true);
    ASSERT_TRUE(wait_for([&] { return w.frames().size() == 5 && w.presented_index() == 0; }, 30000));
    auto go = [&](int f) {
        w.timeline()->seek(double(f) / 4.0);
        w.timeline()->released();
        return wait_for([&] { return w.presented_index() == f && w.frame_sdr() != nullptr; }, 30000);
    };
    ReflectionState r;
    r.enabled = true;
    r.window.cx = 0.2f;
    w.session().set_reflection(r);
    auto* key = w.findChild<QPushButton*>("reflKey");
    auto* prev = w.findChild<QPushButton*>("reflPrevKey");
    auto* clear = w.findChild<QPushButton*>("reflClearKeys");
    auto* cx = w.findChild<QDoubleSpinBox*>("reflCx");
    auto* note = w.findChild<QLabel*>("reflKeysNote");
    ASSERT_TRUE(key && prev && clear && cx && note);
    EXPECT_TRUE(key->isEnabled());
    EXPECT_EQ(key->text(), "Add key");
    key->click();   // frame 1 (index 0): the window as it is
    ASSERT_EQ(w.session().grade.reflection.keys.size(), 1u);
    EXPECT_EQ(key->text(), "Remove key");
    ASSERT_TRUE(go(4));
    EXPECT_EQ(key->text(), "Add key");
    cx->setValue(80.0);   // a change on another frame: a key there
    ASSERT_EQ(w.session().grade.reflection.keys.size(), 2u);
    EXPECT_EQ(w.session().grade.reflection.keys[1].frame, 4);
    EXPECT_FLOAT_EQ(w.session().grade.reflection.keys[1].window.cx, 0.8f);
    EXPECT_FLOAT_EQ(w.session().grade.reflection.keys[0].window.cx, 0.2f);   // the first key kept its window
    EXPECT_EQ(w.timeline()->keys(), (std::vector<int>{0, 4}));
    ASSERT_TRUE(go(2));   // half way: the card shows the window half way
    EXPECT_NEAR(cx->value(), 50.0, 0.051);
    if (qEnvironmentVariableIsSet("RUDRA_GRAB_REFL_KEYS")) {
        w.resize(1600, 1000), w.show();
        QTest::qWait(400);
        const QString to = qEnvironmentVariable("RUDRA_GRAB_REFL_KEYS");
        w.timeline()->grab().save(to + "_timeline.png");
        if (auto* c = w.findChild<QWidget*>("recReflectionCard")) c->grab().save(to + "_card.png");
    }
    EXPECT_NE(note->text().indexOf("2 keys"), -1) << note->text().toStdString();
    {
        const MasterRequest q = w.master_request();   // the masters carry the keys and read them at their frame
        EXPECT_EQ(q.reflection.keys.size(), 2u);
        EXPECT_EQ(q.reflection.frame, 2);
        EXPECT_FLOAT_EQ(reflection_at_frame(q.reflection).window.cx, 0.5f);
    }
    prev->click();   // to the key before
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }, 30000));
    key->click();    // Remove key: the one at frame 4 holds for the whole shot
    ASSERT_EQ(w.session().grade.reflection.keys.size(), 1u);
    EXPECT_NEAR(cx->value(), 80.0, 0.051);
    w.session().undo();   // one undo step: the key is back
    EXPECT_EQ(w.session().grade.reflection.keys.size(), 2u);
    clear->click();   // Clear: this frame's window for the whole shot, no keys
    EXPECT_TRUE(w.session().grade.reflection.keys.empty());
    EXPECT_FLOAT_EQ(w.session().grade.reflection.window.cx, 0.2f);
    EXPECT_TRUE(w.timeline()->keys().empty());
    std::filesystem::remove_all(dir);
    QSettings().clear();
}
#endif

// 1.5 row 59: a click without a drag leaves the window as it was (the press's own dot drew a window of 0.5 %), and a
// drag draws it upright with the shape and the edge kept.
TEST(AppReflection, AClickIsNotADraw) {
    ReflectionWindow old;
    old.ellipse = false, old.cx = 0.3f, old.cy = 0.6f, old.w = 0.2f, old.h = 0.1f, old.angle_deg = 30.0f, old.feather = 0.07f;
    const QSize hd(1920, 1080), uhd(3840, 2160);
    EXPECT_FALSE(app::reflection_drawn_window({100, 100}, {100, 100}, hd, old));
    EXPECT_FALSE(app::reflection_drawn_window({100, 100}, {102, 101}, hd, old));   // under 3 px
    EXPECT_FALSE(app::reflection_drawn_window({100, 100}, {115, 100}, uhd, old));  // under 0.5 % of 3840 (19 px)
    EXPECT_FALSE(app::reflection_drawn_window({0, 0}, {500, 500}, QSize(), old));
    const auto w = app::reflection_drawn_window({192, 108}, {576, 540}, hd, old);
    ASSERT_TRUE(w);
    EXPECT_FLOAT_EQ(w->cx, 0.2f);
    EXPECT_FLOAT_EQ(w->cy, 0.3f);
    EXPECT_FLOAT_EQ(w->w, 0.2f);
    EXPECT_FLOAT_EQ(w->h, 0.4f);
    EXPECT_EQ(w->angle_deg, 0.0f);
    EXPECT_FALSE(w->ellipse);
    EXPECT_FLOAT_EQ(w->feather, 0.07f);
    const auto back = app::reflection_drawn_window({576, 540}, {192, 108}, hd, old);   // either way round
    ASSERT_TRUE(back);
    EXPECT_TRUE(*back == *w);
}

// 1.5 row 59: each control of the card writes its own field. Every control wrote the whole state back from the card,
// so a change to Reflection put the number boxes' rounding (0.1 %) into a drawn window.
TEST(AppReflection, AControlWritesOnlyItsOwnField) {
    Window win("full");
    auto& w = win.w;
    ReflectionState r;
    r.enabled = true;
    r.window.cx = 0.123456f, r.window.cy = 0.654321f, r.window.w = 0.234567f, r.window.h = 0.345678f;
    r.window.feather = 0.012345f, r.window.angle_deg = 12.345f;
    r.glass_falloff = 1.23456;
    w.session().set_reflection(r);
    auto* amount = w.findChild<QSlider*>("reflAmount");
    ASSERT_NE(amount, nullptr);
    auto* glass = w.findChild<QCheckBox*>("reflGlass");
    auto* view = w.findChild<QComboBox*>("reflView");
    auto* cx = w.findChild<QDoubleSpinBox*>("reflCx");
    ASSERT_NE(glass, nullptr);
    ASSERT_NE(view, nullptr);
    ASSERT_NE(cx, nullptr);
    glass->setChecked(true);
    view->setCurrentIndex(1);
    auto same_window_but = [&](const char* what) {
        const ReflectionState& now = w.session().grade.reflection;
        EXPECT_EQ(now.window.cy, r.window.cy) << what;
        EXPECT_EQ(now.window.w, r.window.w) << what;
        EXPECT_EQ(now.window.h, r.window.h) << what;
        EXPECT_EQ(now.window.feather, r.window.feather) << what;
        EXPECT_EQ(now.window.angle_deg, r.window.angle_deg) << what;
        EXPECT_EQ(now.glass_falloff, r.glass_falloff) << what;
    };
    EXPECT_TRUE(w.session().grade.reflection.glass);
    EXPECT_EQ(w.session().grade.reflection.view, "base");
    EXPECT_EQ(w.session().grade.reflection.window.cx, r.window.cx);
    same_window_but("glass and view");
    cx->setValue(40.0);   // X writes X alone
    EXPECT_FLOAT_EQ(w.session().grade.reflection.window.cx, 0.4f);
    same_window_but("X");
    amount->setValue(40);   // a key or a click on the track: Reflection alone
    EXPECT_DOUBLE_EQ(w.session().grade.reflection.amount, 0.4);
    same_window_but("Reflection");
    QSettings().clear();
}

// 7 Dec 2026 (the review of 1.5): while a model reconstructs, the card says Reflection is off and the viewer does not
// show it, so the masters and movies made then leave it off too. The artist's setting is kept for the analytic picture.
TEST(AppReflection, WithAModelOnTheMastersLeaveItOffAsTheCardSays) {
    QSettings().clear();
    app::MainWindow w(false);
    ReflectionState r;
    r.enabled = true;
    r.amount = 0.3;
    w.session().set_reflection(r);
    EXPECT_TRUE(reflection_acts(w.master_request().reflection));   // the analytic reconstruction: it acts
    auto m = fake_models(w, "reflection");
    ASSERT_TRUE(use(w, m->root / "alpha"));
    w.set_use_model(true);
    EXPECT_FALSE(w.master_request().reflection.enabled);
    EXPECT_FALSE(reflection_acts(w.master_request().reflection));
    EXPECT_TRUE(w.session().grade.reflection.enabled);
    EXPECT_DOUBLE_EQ(w.session().grade.reflection.amount, 0.3);
    w.set_use_model(false);
    EXPECT_TRUE(reflection_acts(w.master_request().reflection));
    QSettings().clear();
}

#if defined(RUDRA_APP_VIEWER) && defined(RUDRA_HAVE_STILL_DECODE)
// 7 Dec 2026 (the review of 1.5, row 56): the Reflection preview is worked out off the UI thread. One that came back
// after Reflection stopped acting (an undo, a switch off) was put on screen: the viewer showed a reflection taken out
// while the card said nothing changed. Now a preview for a state or a frame that no longer holds is dropped.
TEST(AppReflection, APreviewThatNoLongerHoldsIsDropped) {
    QSettings().clear();
    app::MainWindow w(true);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    w.open_source(QString::fromStdString((std::filesystem::path(RUDRA_GOLDEN_DIR) / "decode").string()));
    ASSERT_GE(w.frame_count(), 2u);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    w.set_aces_viewer(false);   // the analytic picture, where Reflection shows (a workstation may have the ACES model)
    w.set_use_model(false, false);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    ReflectionState on;
    on.enabled = true;
    on.amount = 0.5;
    EXPECT_FALSE(reflection_acts(w.master_request().reflection));
    w.session().set_reflection(on);   // a preview starts
    ReflectionState off = on;
    off.enabled = false;
    w.session().set_reflection(off);  // and Reflection stops acting before it is back
    ASSERT_TRUE(wait_for([&] { return !w.reflection_preview_running(); }, 30000));
    QApplication::processEvents();
    EXPECT_FALSE(w.reflection_preview_shown());
    // On again, it is shown; off again, the viewer's own picture comes back.
    w.session().set_reflection(on);
    ASSERT_TRUE(wait_for([&] { return w.reflection_preview_shown(); }, 30000));
    w.session().set_reflection(off);
    EXPECT_FALSE(w.reflection_preview_shown());
    QSettings().clear();
}

// 1.5 row 59: Draw is one pointer mode among the others, a click is not a draw, and a draw (Reflection turned on with
// it) is one undo step.
TEST(AppReflection, ADrawIsOneUndoStepAndOnePointerMode) {
    QSettings().clear();
    app::MainWindow w(true);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    w.open_source(QString::fromStdString((std::filesystem::path(RUDRA_GOLDEN_DIR) / "decode").string()));
    ASSERT_GE(w.frame_count(), 1u);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    const ReflectionState before = w.session().grade.reflection;
    ASSERT_FALSE(before.enabled);
    // One pointer mode at a time: Draw puts the brush away, and the brush, Calibrate and the region pick put Draw away.
    w.arm_mask(0);
    ASSERT_EQ(w.session().painted_band(), 0);
    w.set_reflection_drawing(true);
    EXPECT_TRUE(w.reflection_drawing());
    EXPECT_EQ(w.session().painted_band(), -1);
    w.arm_mask(0);
    EXPECT_FALSE(w.reflection_drawing());
    w.set_reflection_drawing(true);
    w.arm_calibration(0);
    EXPECT_FALSE(w.reflection_drawing());
    w.arm_calibration(-1);
    w.set_reflection_drawing(true);
    w.session().set_region_enabled(true);
    w.arm_region_pick(true);
    EXPECT_FALSE(w.reflection_drawing());
    w.arm_region_pick(false);
    // Draw alone does not turn Reflection on (an undo step of its own before); a click changes nothing and Draw stays.
    w.set_reflection_drawing(true);
    EXPECT_TRUE(w.session().grade.reflection == before);
    EXPECT_TRUE(w.reflection_drag(40, 30, 40, 30));
    EXPECT_TRUE(w.reflection_drag_end());
    EXPECT_TRUE(w.session().grade.reflection == before);
    EXPECT_TRUE(w.reflection_drawing());
    // A drag: Reflection on and the window drawn, Draw off, and one undo puts all of it back.
    EXPECT_TRUE(w.reflection_drag(10, 10, 10, 10));
    EXPECT_TRUE(w.reflection_drag(10, 10, 30, 20));
    EXPECT_TRUE(w.reflection_drag(30, 20, 60, 40));
    EXPECT_TRUE(w.reflection_drag_end());
    EXPECT_FALSE(w.reflection_drawing());
    EXPECT_TRUE(w.session().grade.reflection.enabled);
    EXPECT_FALSE(w.session().grade.reflection.window == before.window);
    w.session().undo();
    EXPECT_TRUE(w.session().grade.reflection == before);
    QSettings().clear();
}

// 10 Dec 2026 (Ahmed): a free shape drawn point by point or freehand, its points edited on the picture, and Autokey off
// moving every key by the same change.
TEST(AppReflection, AFreeShapeIsDrawnEditedAndKeyed) {
    QSettings().clear();
    app::MainWindow w(true);
    w.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&w));
    w.open_source(QString::fromStdString((std::filesystem::path(RUDRA_GOLDEN_DIR) / "decode").string()));
    ASSERT_GE(w.frame_count(), 2u);
    ASSERT_TRUE(wait_for([&] { return w.presented_index() == 0; }));
    auto* shape = w.findChild<QComboBox*>("reflShape");
    auto* autokey = w.findChild<QCheckBox*>("reflAutokey");
    auto* feather = w.findChild<QDoubleSpinBox*>("reflFeather");
    ASSERT_TRUE(shape && autokey && feather);
    ReflectionState on;
    on.enabled = true;
    w.session().set_reflection(on);
    shape->setCurrentIndex(2);   // Free: starts from the ellipse that was there
    ASSERT_TRUE(w.session().grade.reflection.window.free);
    EXPECT_EQ(w.session().grade.reflection.window.points.size(), 8u);
    // point by point: three clicks, then the first point again closes it
    w.set_reflection_drawing(true);
    const double pts[3][2] = {{10, 10}, {40, 12}, {25, 30}};
    for (const auto& p : pts) {
        EXPECT_TRUE(w.reflection_drag(p[0], p[1], p[0], p[1]));
        EXPECT_TRUE(w.reflection_drag_end());
    }
    EXPECT_TRUE(w.reflection_drawing());
    EXPECT_TRUE(w.reflection_drag(10, 10, 10, 10));
    EXPECT_TRUE(w.reflection_drag_end());
    EXPECT_FALSE(w.reflection_drawing());
    const ReflectionWindow drawn = w.session().grade.reflection.window;
    ASSERT_TRUE(drawn.free);
    ASSERT_EQ(drawn.points.size(), 3u);
    const QSize fs(w.frame_sdr()->width(), w.frame_sdr()->height());
    const auto p0 = reflection_point_px(drawn, 0, fs.width(), fs.height());
    EXPECT_NEAR(p0[0], 10.0, 0.01);
    EXPECT_NEAR(p0[1], 10.0, 0.01);
    // Edit points: drag point 2 somewhere else (one undo step)
    w.set_reflection_editing(true);
    ASSERT_TRUE(w.reflection_editing());
    const auto before_edit = w.session().grade.reflection;
    EXPECT_TRUE(w.reflection_drag(40, 12, 40, 12));
    EXPECT_TRUE(w.reflection_drag(40, 12, 44, 18));
    EXPECT_TRUE(w.reflection_drag(44, 18, 48, 22));
    EXPECT_TRUE(w.reflection_drag_end());
    const auto p1 = reflection_point_px(w.session().grade.reflection.window, 1, fs.width(), fs.height());
    EXPECT_NEAR(p1[0], 48.0, 0.01);
    EXPECT_NEAR(p1[1], 22.0, 0.01);
    w.session().undo();
    EXPECT_TRUE(w.session().grade.reflection == before_edit);
    w.set_reflection_editing(false);
    // the edge softens inward too
    feather->setValue(-2.0);
    EXPECT_FLOAT_EQ(w.session().grade.reflection.window.feather, -0.02f);
    // Autokey off with two keys: a change between them moves both by the same amount
    ReflectionState r = w.session().grade.reflection;
    r.keys = {{0, r.window, 1.0}, {1, r.window, 1.0}};
    r.keys[1].window.cx += 0.1f;
    w.session().set_reflection(r);
    autokey->setChecked(false);
    auto* cx = w.findChild<QDoubleSpinBox*>("reflCx");
    ASSERT_TRUE(cx);
    // frame 0 is a key: that key alone
    cx->setValue(cx->value() + 5.0);
    EXPECT_NEAR(w.session().grade.reflection.keys[0].window.cx, cx->value() / 100.0, 1e-4);   // as the box shows it
    EXPECT_NEAR(w.session().grade.reflection.keys[0].window.cx - r.keys[0].window.cx, 0.05f, 0.006);
    EXPECT_NEAR(w.session().grade.reflection.keys[1].window.cx, r.keys[1].window.cx, 1e-6);
    QSettings().clear();
}
#endif
