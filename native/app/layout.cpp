// The main window's layout: the "Pro direction" boards (RUDRA Studio Desktop
// canvas, "Pro direction: main window").
//
// A unified toolbar (the sidebar toggle, the shot's name, the Reconstruct /
// Grade / Deliver tabs in the middle, the machine pill, Probe, Scopes, the
// inspector and Export on the right); the sidebar library (open by path, the
// shots, collections from the clipping lane, the probe card and the model
// card); the viewer on its neutral surround with its compare bar and badges,
// the colour pipeline under it and the timeline (timecode, round transport,
// the filmstrip with its clipping lane); and the inspector's grouped cards.
// Every control the Studio page names keeps that page's id as its object
// name, so every action, handler and read-out behaves as before.

#include <QAction>
#include <QIcon>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QApplication>
#include <QCheckBox>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QSettings>
#include <QScrollBar>
#include <QIcon>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <initializer_list>
#include <tuple>
#include <cmath>
#include <QGridLayout>
#include <QTextDocumentFragment>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QEvent>
#include <QLabel>
#include <QProgressBar>
#include <QUrl>
#include <QScrollBar>
#include <QLineEdit>
#include <QMenuBar>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>

#include "main_window.hpp"
#include "theme.hpp"
#include "media_library.hpp"
#include "live_scan.hpp"
#include "pixel_scan.hpp"
#include "dead_pixels_view.hpp"
#include "log_panel.hpp"
#include "startup.hpp"
#include "genfill_review.hpp"
#include "region_editor.hpp"
#include "scope_widgets.hpp"
#include "source_panel.hpp"
#include "widgets.hpp"
#include "flow_layout.hpp"

#ifdef RUDRA_APP_VIEWER
#include "rudra/render/viewer_window.hpp"
#endif
#include "rudra/deliver/exr.hpp"   // 1.3.2: the EXR compressions Deliver lists

namespace rudra::app {
namespace {

QLabel* label(const QString& text, const QString& id = {}, const QString& role = {}, QWidget* parent = nullptr) {
    auto* l = new QLabel(text, parent);
    if (!id.isEmpty()) l->setObjectName(id);
    if (!role.isEmpty()) l->setProperty("role", role);
    return l;
}

QVBoxLayout* column(QWidget* w, int margin = 0, int spacing = 0) {
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(margin, margin, margin, margin);
    v->setSpacing(spacing);
    return v;
}

QWidget* styled(const QString& id = {}, const QString& role = {}) {
    auto* w = new QWidget;
    if (!id.isEmpty()) w->setObjectName(id);
    if (!role.isEmpty()) w->setProperty("role", role);
    w->setAttribute(Qt::WA_StyledBackground, true);
    return w;
}

// A .ctl block: padded, spaced.
QWidget* ctl(QWidget* parent = nullptr) {
    auto* w = new QWidget(parent);
    w->setProperty("role", "ctl");
    return w;
}

// A .prow / .field / .ro: a key on the left, a value on the right.
// The head of a read-only card (18 Nov 2026, 1.2.6, user feedback: which panels can be
// edited and which only report?). Every card that only reports gets this head: an "i",
// its title, and a "Read-only" tag on the right; the card itself is drawn as info
// (kind="info": no fill, a thin outline), never as a control. A card of controls keeps
// the filled look, and every control in it has a box, a switch or a button.
QWidget* info_head(const QString& title, const QString& tip, QWidget* card) {
    card->setProperty("kind", "info");
    card->setToolTip(tip);
    auto* w = new QWidget(card);
    w->setProperty("role", "info-head");
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 2);
    h->setSpacing(6);
    auto* i = label(QStringLiteral("i"), {}, "info-icon", w);
    i->setAlignment(Qt::AlignCenter);
    i->setFixedSize(14, 14);
    h->addWidget(i, 0, Qt::AlignVCenter);
    auto* t = label(title, {}, "card-head", w);
    t->setWordWrap(true);
    h->addWidget(t, 1);
    h->addWidget(label(QStringLiteral("Read-only"), {}, "ro-tag", w), 0, Qt::AlignVCenter);
    return w;
}

QWidget* row(const QString& key, QLabel* value, const QString& role = "prow") {
    auto* w = new QWidget;
    w->setProperty("role", role);
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 3, 0, 3);
    h->setSpacing(6);
    h->addWidget(label(key, {}, "key"));
    h->addStretch(1);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(value);
    return w;
}

}  // namespace


namespace {
// The strip over the picture (18 Nov 2026, 1.2.6, user feedback: text cut off at 1080p).
// Wide: the HDR badge on the left, the view controls in the middle, MaxCLL on the right, one
// row. Narrower than the three ask for (1920 x 1080 at 125 % or 150 % with the scopes open):
// the badges keep the first row and the view controls take a row of their own, centred,
// wrapping again if they must. Nothing is squeezed under its own text.
// 1.2.6 (user feedback: a cleaner UI, no function lost): a card's head that folds its body on
// a click, with a ▸ / ▾ at its end, remembered under `key`. The head is not a button, so a
// read-only card stays one (it holds nothing to edit).
class FoldOnClick final : public QObject {
public:
    FoldOnClick(QWidget* head, QLabel* glyph, std::vector<QWidget*> body, std::vector<QWidget*> folded, QString key,
                bool open_by_default)
        : QObject(head), glyph_(glyph), body_(std::move(body)), folded_(std::move(folded)), key_(std::move(key)) {
        head->setCursor(Qt::PointingHandCursor);
        head->installEventFilter(this);
        set(QSettings().value(key_, open_by_default).toBool());
    }
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::MouseButtonRelease) {
            set(!open_);
            QSettings().setValue(key_, open_);
            return true;
        }
        return false;
    }

private:
    void set(bool open) {
        open_ = open;
        glyph_->setText(open ? QStringLiteral("\u25BE") : QStringLiteral("\u25B8"));
        for (QWidget* w : body_) w->setProperty("folded", !open), w->setVisible(open);
        for (QWidget* w : folded_) w->setVisible(!open);
    }
    QLabel* glyph_;
    std::vector<QWidget*> body_, folded_;
    QString key_;
    bool open_ = true;
};

// 1.5: the timeline's bar fits a narrow centre: the zoom slider goes first, then the position, the length between in
// and out, and the shuttle (the keys still work). Simple hides them all itself.
class TimelineBarFit final : public QObject {
public:
    TimelineBarFit(QWidget* bar, std::vector<std::pair<QWidget*, int>> drops) : QObject(bar), bar_(bar), drops_(std::move(drops)) {}
    bool eventFilter(QObject* o, QEvent* e) override {
        if (o == bar_ && (e->type() == QEvent::Resize || e->type() == QEvent::Show) && !bar_->property("simple").toBool() &&
            !bar_->property("strip").toBool())
            for (const auto& [w, at_least] : drops_) w->setVisible(bar_->width() >= at_least);
        return false;
    }

private:
    QWidget* bar_;
    std::vector<std::pair<QWidget*, int>> drops_;
};

class StripFit final : public QObject {
public:
    StripFit(QWidget* strip, QGridLayout* grid, QWidget* left, QWidget* middle, QWidget* right)
        : QObject(strip), strip_(strip), grid_(grid), left_(left), middle_(middle), right_(right) {
        place(false);
    }
    bool eventFilter(QObject* o, QEvent* e) override {
        if (o == strip_ && (e->type() == QEvent::Resize || e->type() == QEvent::LayoutRequest)) fit();
        return false;
    }

private:
    void fit() {
        const QMargins m = grid_->contentsMargins();
        const int need = left_->sizeHint().width() + middle_->sizeHint().width() + right_->sizeHint().width() +
                         2 * grid_->horizontalSpacing() + m.left() + m.right();
        const bool narrow = strip_->width() < need;
        if (narrow != narrow_) place(narrow);
    }
    void place(bool narrow) {
        narrow_ = narrow;
        for (QWidget* w : {left_, middle_, right_}) grid_->removeWidget(w);
        grid_->addWidget(left_, 0, 0);
        grid_->addWidget(right_, 0, 2);
        if (narrow) grid_->addWidget(middle_, 1, 0, 1, 3, Qt::AlignHCenter);
        else grid_->addWidget(middle_, 0, 1);
        // The strip's height changes with it: the column it is in lays out now, not on a later pass.
        grid_->activate();
        strip_->updateGeometry();
        if (QWidget* p = strip_->parentWidget(); p && p->layout()) p->layout()->activate();
    }
    QWidget* strip_;
    QGridLayout* grid_;
    QWidget *left_, *middle_, *right_;
    bool narrow_ = false;
};

// A right-hand column never slides sideways (4 Nov 2026). The columns are fixed-width
// scroll areas with the horizontal bar hidden; anything wider than the column (a long
// path, the container line) left a hidden horizontal range that a trackpad swipe or
// Shift+wheel panned, so the panel seemed to float and its right edge was cut off.
// Now the content is held to the viewport's width (labels wrap) and the horizontal
// position is locked at 0.
class PinWidth final : public QObject {
public:
    PinWidth(QScrollArea* s, QWidget* col) : QObject(s), s_(s), col_(col) {}
    bool eventFilter(QObject* o, QEvent* e) override {
        if (o == s_->viewport() && e->type() == QEvent::Resize) {
            col_->setMaximumWidth(s_->viewport()->width());
            // Keep the card edges aligned to the fixed footer, even with a vertical scrollbar.
            if (col_->objectName() == "railColumn") {
                const int gutter = std::max(0, s_->contentsRect().width() - s_->viewport()->width());
                col_->layout()->setContentsMargins(14,14,std::max(4,14-gutter),14);
            }
            wrap_labels();
        }
        if (o == col_ && e->type() == QEvent::LayoutRequest) wrap_labels();   // labels made later (status lines)
        return false;
    }
    void wrap_labels() const {
        for (auto* l : col_->findChildren<QLabel*>())
            if (!l->wordWrap() && !l->property("nowrap").toBool()) {
                l->setWordWrap(true);
                l->setMinimumWidth(0);
            }
    }

private:
    QScrollArea* s_;
    QWidget* col_;
};
void pin_column(QScrollArea* s, QWidget* col) {
    auto* pin = new PinWidth(s, col);
    s->viewport()->installEventFilter(pin);
    col->installEventFilter(pin);
    pin->wrap_labels();
    col->setMaximumWidth(s->viewport()->width());
    auto* bar = s->horizontalScrollBar();
    QObject::connect(bar, &QScrollBar::valueChanged, bar, [bar](int v) { if (v != 0) bar->setValue(0); });
    QObject::connect(bar, &QScrollBar::rangeChanged, bar, [bar] { bar->setValue(0); });
}
}  // namespace

void MainWindow::build_ui(bool with_viewer) {
    auto* app = styled("app");
    auto* v = column(app);
    v->addWidget(build_toolbar());
    auto* body = styled("body");
    auto* h = new QHBoxLayout(body);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    rail_left_ = build_left_rail();
    rail_right_ = build_right_rail();
    h->addWidget(rail_left_);
    // 8 Nov 2026: the viewer column takes the width that is left and never asks for more, so the
    // window fits the screen: the rails (Grade, Deliver on the right) were pushed off a 1080p
    // screen when a toolbar row was wider than the space between them. Its rows wrap instead.
    auto* centre = build_centre(with_viewer);
    {
        QSizePolicy p = centre->sizePolicy();
        p.setHorizontalPolicy(QSizePolicy::Ignored);
        centre->setSizePolicy(p);
        centre->setMinimumWidth(0);
    }
    h->addWidget(centre, 1);
    // The scopes beside the viewer (29 Oct 2026): their own column, shown or hidden
    // with the Scopes button on the viewer bar, the toolbar's scope icon or S.
    {
        scopes_dock_ = styled("scopesDock", "rail-right");
        scopes_dock_->setFixedWidth(300);
        auto* dv = column(scopes_dock_);
        auto* scroll = new QScrollArea(scopes_dock_);
        scroll->setObjectName("scopesScroll");
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* inner = new QWidget(scroll);
        inner->setObjectName("scopesInner");
        auto* iv = column(inner, 12, 12);
        scopes_->setParent(inner);
        iv->addWidget(scopes_);
        iv->addStretch(1);
        scroll->setWidget(inner);
        pin_column(scroll, inner);
        dv->addWidget(scroll, 1);
        h->addWidget(scopes_dock_);
    }
    // 1.5 final (6 Dec 2026, approved mockup p18): the waveform floats over the picture, in nits, and drags by its
    // handle. A frameless tool window, because the native viewer covers any widget placed over it.
    {
        scope_float_ = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint);
        scope_float_->setObjectName("scopeFloat");
        scope_float_->setAttribute(Qt::WA_StyledBackground, true);
        scope_float_->setAttribute(Qt::WA_ShowWithoutActivating, true);
        scope_float_->setAttribute(Qt::WA_TranslucentBackground, true);   // see-through, as the picture widgets
        scope_float_->setFixedSize(310, 178);
        auto* fv = column(scope_float_, 12, 6);
        fv->setContentsMargins(14, 10, 12, 12);
        auto* head = new QWidget(scope_float_);
        auto* fh = new QHBoxLayout(head);
        fh->setContentsMargins(0, 0, 0, 0);
        fh->addWidget(label(QStringLiteral("WAVEFORM \u00b7 NITS"), "scopeFloatTitle", "section", head));
        fh->addStretch(1);
        auto* grip = label(QStringLiteral("\u2807"), "scopeFloatGrip", "grip", head);
        grip->setToolTip(QStringLiteral("Drag to move the waveform"));
        grip->setCursor(Qt::SizeAllCursor);
        fh->addWidget(grip);
        fv->addWidget(head);
        float_wave_ = new ScopePlot(QStringLiteral("floatWave"), ScopePlot::Kind::Waveform, 128, scope_float_);
        float_wave_->set_text_shown(true);
        fv->addWidget(float_wave_);
        head->setCursor(Qt::SizeAllCursor);
        head->installEventFilter(this);
        grip->installEventFilter(this);
        head->setProperty("scopeDrag", true);
        grip->setProperty("scopeDrag", true);
        scope_float_->hide();
        if (auto* vb = findChild<QWidget*>("viewer")) vb->installEventFilter(this);   // follows the picture
        installEventFilter(this);                                                     // and the window
        connect(viewer_stack_, &QStackedWidget::currentChanged, this, [this] { place_scope_float(); });
    }
    build_picture_widgets();
    h->addWidget(rail_right_);
    // 1.3: the Batch tab takes the whole body (its own list and panel); the toolbar stays.
    body_stack_ = new QStackedWidget(app);
    body_stack_->setObjectName("bodyStack");
    body_stack_->addWidget(body);
    connect(body_stack_, &QStackedWidget::currentChanged, this, [this] { place_scope_float(); });
    // 1.5 (4 Dec 2026, Ahmed: "a log panel down to add any logs there"): the Log along the bottom of the window,
    // under the viewer, the rails and the Batch page, as Resolve's and Nuke's consoles are. Its top edge drags.
    auto* split = new QSplitter(Qt::Vertical, app);
    split->setObjectName("bodySplit");
    split->setChildrenCollapsible(false);
    split->setHandleWidth(3);
    split->addWidget(body_stack_);
    log_panel_ = new LogPanel(split);
    log_panel_->set_log_file(app_log_path());
    split->addWidget(log_panel_);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 0);
    auto fit = [this, split](bool open) {
        split->handle(1)->setEnabled(open);
        split->handle(1)->setCursor(open ? Qt::SplitVCursor : Qt::ArrowCursor);
        const int total = std::max(split->height(), 400);
        const int h = open ? std::min(log_panel_->open_height(), total - 240) : LogPanel::kBarHeight;
        split->setSizes({total - h, h});
    };
    // 1.5 final (design audit): the log hides until it is needed. Folded with nothing to say, the panel is not there at
    // all; open it with View > Log (Ctrl+L), and a warning or an error brings its bar back by itself.
    auto fit_shown = [this, split, fit](bool open) {
        const bool problems = log_panel_->count(LogPanel::Level::Warning) + log_panel_->count(LogPanel::Level::Error) > 0;
        const bool requested = open || problems || !QSettings().value("ui/logHidesWhenFolded", true).toBool();
        if (picture_only_) restore_log_=requested;
        log_panel_->setVisible(!picture_only_ && requested);
        fit(open);
        (void)split;
    };
    log_panel_->opened = fit_shown;
    log_panel_->logged = [this, fit_shown](LogPanel::Level l) {
        if (l != LogPanel::Level::Info && log_panel_->isHidden()) fit_shown(log_panel_->is_open());
    };
    connect(split, &QSplitter::splitterMoved, this, [this, split] {
        if (log_panel_->is_open()) log_panel_->set_open_height(split->sizes().value(1));
    });
    QTimer::singleShot(0, this, [fit_shown, this] { fit_shown(log_panel_->is_open()); });
    v->addWidget(split, 1);
    setCentralWidget(app);
    menuBar()->setFixedHeight(28);
    preview_scopes_ = styled("studioScopes");
    auto* row = column(preview_scopes_, 0, 0);
    row->setContentsMargins(10, 4, 10, 8);
    preview_scopes_->setFixedHeight(180);
    preview_scopes_->hide();
    static_cast<QVBoxLayout*>(centre->layout())->addWidget(preview_scopes_);
}

#include "preview_style.inc"

QWidget* MainWindow::build_toolbar() {
    auto* bar = styled("toolbar");
    bar->setFixedHeight(52);
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(12, 0, 14, 0);
    h->setSpacing(10);
    i_media_ = new IconButton("iMedia", IconButton::Glyph::Sidebar, "Show or hide the sidebar", bar);
    i_media_->setFixedSize(32, 28);
    connect(i_media_, &QToolButton::clicked, this, [this] { run("rail-left"); });
    h->addWidget(i_media_);
    auto* title = new QWidget(bar);
    auto* tv = column(title, 0, 0);
    tv->addStretch(1);
    tv->addWidget(label("No shot open", "shotTitle", {}, title));
    tv->addWidget(label("Drop or import a video, image or sequence", "shotSub", {}, title));
    tv->addStretch(1);
    title->setMinimumWidth(200);
    title->setObjectName("previewShotInfo");
    title->setMinimumWidth(100);
    h->addWidget(title);
    preview_brand_ = new QWidget(bar);
    auto* brand = new QHBoxLayout(preview_brand_);
    brand->setContentsMargins(0,0,0,0);
    brand->setSpacing(7);
    auto* mark = new QLabel(preview_brand_);
    // The preview folder can carry its own mark; a package has the app's.
    const QString own_mark = QCoreApplication::applicationDirPath() + "/studio.png";
    mark->setPixmap(QIcon(QFile::exists(own_mark) ? own_mark : QStringLiteral(":/assets/rudra-mark-large.png")).pixmap(26,26));
    brand->addWidget(mark);
    brand->addWidget(label("RUDRA", "studioName", {}, preview_brand_));
    preview_brand_->hide();
    h->addWidget(preview_brand_);
    h->addStretch(1);
    // Check is Simple's (29 Oct 2026): Look, Check, Deliver; Full keeps Reconstruct, Grade, Deliver.
    tabs_ = new Seg("itabs", {{"rec", "Reconstruct"}, {"grade", "Grade"}, {"check", "Check"}, {"deliver", "Deliver"}, {"batch", "Queue"}}, bar);
    tabs_->button("rec")->setObjectName("tabRec");
    tabs_->button("grade")->setObjectName("tabGrade");
    tabs_->button("check")->setObjectName("tabCheck");
    tabs_->button("check")->hide();
    tabs_->button("deliver")->setObjectName("tabDeliver");
    tabs_->button("batch")->setObjectName("tabBatch");   // 1.3: both queues in one tab (batch_page.hpp)
    tabs_->button("batch")->setToolTip("Shots waiting to render, and the video exports");
    tabs_->clicked = [this](const QString& k) {
        if (picture_only_) set_picture_only(false);    // a tab brings its panels back
        if (!session_.rail_right) run("rail-right");   // a tab brings its inspector back
        show_tab(k);
    };
    tabs_->setFixedHeight(30);
    h->addWidget(tabs_, 0, Qt::AlignVCenter);
    h->addStretch(1);

    auto* pill = styled("devicePill");
    pill->setFixedHeight(24);
    auto* ph = new QHBoxLayout(pill);
    ph->setContentsMargins(10, 0, 10, 0);
    ph->setSpacing(6);
    lamp_ = label("", "lamp", "lamp", pill);
    lamp_->setFixedSize(6, 6);
    device_ = label("\u2014", "device", "pill", pill);
    ph->addWidget(lamp_, 0, Qt::AlignVCenter);
    ph->addWidget(device_, 0, Qt::AlignVCenter);
    h->addWidget(pill, 0, Qt::AlignVCenter);

    ws_ = new Seg("wsswitch", {{"simple", "Simple"}, {"full", "Full"}}, bar);
    ws_->button("simple")->setObjectName("wsSimple");
    ws_->button("full")->setObjectName("wsFull");
    ws_->button("simple")->setToolTip("Look, Check, Deliver: the controls most shots need");
    ws_->button("full")->setToolTip("Everything");
    ws_->clicked = [this](const QString& k) { set_workspace(k); };
    ws_->setFixedHeight(26);
    h->addWidget(ws_, 0, Qt::AlignVCenter);

    probe_btn_ = new QPushButton("Probe", bar);
    probe_btn_->setObjectName("probeBtn");
    probe_btn_->setCheckable(true);
    probe_btn_->setToolTip("Read one pixel: baseline, RUDRA, and whether the SDR clipped there");
    connect(probe_btn_, &QPushButton::clicked, this, [this](bool on) {
        probe_on_ = on;
        if (!on) probe_pixel(std::nullopt);
        // 1.2.6: the Probe card is there while Probe is on (it was a card of dashes the rest of the time)
        if (auto* p = findChild<QWidget*>("probePanelWrap")) p->setVisible(on && workspace_ != "simple");
    });
    probe_btn_->setFixedHeight(28);
    h->addWidget(probe_btn_, 0, Qt::AlignVCenter);
    i_scopes_ = new IconButton("iScopes", IconButton::Glyph::Scopes, "Scopes", bar);
    i_inspector_ = new IconButton("iInspector", IconButton::Glyph::Inspector, "Inspector", bar);
    auto* i_export = new IconButton("iExport", IconButton::Glyph::Export, "Export\u2026", bar);
    // 16 Nov 2026 (1.2.5): Check this computer, with a dot when something wants a look (system_check.hpp).
    auto* i_check = new IconButton("iCheck", IconButton::Glyph::Check, "Check this computer", bar);
    auto* i_help = new IconButton("iHelp", IconButton::Glyph::Help, "Keyboard shortcuts", bar);
    for (auto* b : {i_scopes_, i_inspector_, i_export, i_help}) {
        b->setFixedSize(32, 28);
        h->addWidget(b);
    }
    i_check->setFixedSize(32, 28);   // placed beside Panels below (10 Dec 2026)
    connect(i_inspector_, &QToolButton::clicked, this, [this] { run("rail-right"); });
    // 1.5 final (4 Dec 2026, design audit approved by Ahmed): one toolbar, like Final Cut Pro's. The shot on the left,
    // the tabs in the middle, Auto and Render on the right, and one blue button: Render. The machine pill, Simple /
    // Full, Probe, Scopes, Export, Check this computer and the shortcuts are in the menus (View, Window, File, Help);
    // the widgets stay for what reads them, hidden.
    // 10 Dec 2026 (Ahmed): Check this computer back on the toolbar, beside Panels, so its dot (something wants a look)
    // is seen; Help > Check this computer… stays.
    for (QWidget* x : std::initializer_list<QWidget*>{pill, ws_, probe_btn_, i_scopes_, i_export, i_help}) x->hide();
    auto* tb_auto = new QPushButton("Auto", bar);
    tb_auto->setObjectName("tbAuto");
    tb_auto->setToolTip("Set this shot up in one click: the source curve, the route, AI fill and a master, with the reason "
                        "(Deliver > Auto)");
    tb_auto->setFixedHeight(30);
    connect(tb_auto, &QPushButton::clicked, this, [this] { run_auto(); });
    // 1.5 final (Ahmed, 5 Dec 2026: every render starts in Batch): the blue button adds the shot, with the Deliver tab's
    // settings, to Batch; Batch renders (analytic or learned), one shot after another.
    auto* tb_render = new QPushButton("Add to Queue", bar);
    tb_render->setObjectName("tbRender");
    tb_render->setProperty("role", "primary");
    tb_render->setToolTip("Add this shot to Queue with the Deliver tab's settings (Ctrl+B); Queue renders it");
    tb_render->setFixedHeight(30);
    connect(tb_render, &QPushButton::clicked, this, [this] { run("batch-add"); });
    // 1.5 final (6 Dec 2026, approved mockup p18): Panels | Picture only. Picture only hides the panels beside the
    // picture (the sidebar, the inspector, the scopes column); Tab does the same from anywhere but a text field.
    panels_seg_ = new Seg("panelsSeg", {{"panels", "Panels"}, {"picture", QStringLiteral("Full screen")}}, bar);
    panels_seg_->button("panels")->setObjectName("panelsBtn");
    panels_seg_->button("picture")->setObjectName("pictureOnlyBtn");
    panels_seg_->button("panels")->setToolTip("The sidebar and the inspector beside the picture (Tab)");
    panels_seg_->button("picture")->setToolTip("Full screen with the viewer controls and timeline (Tab)");
    panels_seg_->clicked = [this](const QString& k) { set_picture_only(k == "picture"); };
    panels_seg_->setFixedHeight(30);
    h->addWidget(panels_seg_, 0, Qt::AlignVCenter);
    h->addSpacing(4);
    h->addWidget(i_check, 0, Qt::AlignVCenter);
    {
        auto* tab_key = new QAction(QStringLiteral("Full screen"), this);
        tab_key->setObjectName("act:picture-only");
        tab_key->setShortcut(QKeySequence(Qt::Key_Tab));
        tab_key->setShortcutContext(Qt::WindowShortcut);
        connect(tab_key, &QAction::triggered, this, [this] {
            // a text field keeps Tab for moving on to the next field
            QWidget* f = QApplication::focusWidget();
            if (f && (f->inherits("QLineEdit") || f->inherits("QAbstractSpinBox") || f->inherits("QPlainTextEdit") ||
                      f->inherits("QTextEdit") || f->inherits("QComboBox"))) {
                f->nextInFocusChain()->setFocus(Qt::TabFocusReason);
                return;
            }
            set_picture_only(!picture_only_);
        });
        addAction(tab_key);
    }
    h->addSpacing(6);
    h->addWidget(tb_auto, 0, Qt::AlignVCenter);
    h->addWidget(tb_render, 0, Qt::AlignVCenter);
    connect(i_scopes_, &QToolButton::clicked, this, [this] { run("scopes"); });
    connect(i_export, &QToolButton::clicked, this, [this] { open_export_sheet(); });
    connect(i_check, &QToolButton::clicked, this, [this] { run("system-check"); });
    connect(i_help, &QToolButton::clicked, this, [this] { run("shortcuts"); });
    return bar;
}

QWidget* MainWindow::build_left_rail() {
    auto* rail = styled("railLeft", "rail-left");
    rail->setFixedWidth(264);   // 1.5: the Media panel's header (Import, view, more) and kind filter need the room
    auto* v = column(rail, 0, 4);
    v->setContentsMargins(14, 14, 14, 14);

    // Open by path: the board's search field.
    auto* seq = new QWidget(rail);
    auto* sh = new QHBoxLayout(seq);
    sh->setContentsMargins(0, 0, 0, 0);
    sh->setSpacing(6);
    seq_path_ = new PathEdit(seq);   // elides in the middle when not edited (14 Nov 2026)
    seq_path_->setObjectName("seqPath");
    seq_path_->setPlaceholderText("Open a folder of frames\u2026");
    seq_path_->setToolTip("A folder of frames, read where it sits: nothing is copied.");
    auto* seq_open = new QPushButton("Open", seq);
    seq_open->setObjectName("seqOpen");
    seq_open->setToolTip("Open the shot at that path");
    auto open_path = [this] {
        const QString p = seq_path_->text().trimmed();
        if (!p.isEmpty()) open_source(p);
    };
    connect(seq_open, &QPushButton::clicked, this, open_path);
    connect(seq_path_, &QLineEdit::returnPressed, this, open_path);
    sh->addWidget(seq_path_, 1);
    sh->addWidget(seq_open);
    v->addWidget(seq);
    auto* note = label("", "seqNote", "seq-note", rail);
    note->hide();
    v->addWidget(note);

    auto* shots_head = new QWidget(rail);
    auto* shh = new QHBoxLayout(shots_head);
    shh->setContentsMargins(0, 0, 8, 0);
    shh->addWidget(label("Shots", {}, "section"));
    shh->addStretch(1);
    shot_count_ = label("0", "shotCount", {}, shots_head);
    shh->addWidget(shot_count_, 0, Qt::AlignBottom);
    v->addWidget(shots_head);

    auto* dz = new QFrame(rail);
    dz->setObjectName("dropzone");
    auto* dv = column(dz, 12, 4);
    dv->addWidget(label("Drop footage here", {}, "drop-b"), 0, Qt::AlignHCenter);
    dv->addWidget(label("a frame or a folder of frames", {}, "drop-t"), 0, Qt::AlignHCenter);
    dv->addWidget(label("or", {}, "drop-or"), 0, Qt::AlignHCenter);
    auto* browse = new QPushButton("Open\u200a\u2026", dz);
    browse->setObjectName("browseBtn");
    browse->setProperty("role", "primary");
    connect(browse, &QPushButton::clicked, this, [this] { run("open"); });
    dv->addWidget(browse, 0, Qt::AlignHCenter);
    v->addWidget(dz);

    auto* shots = styled("shots", "shots");
    column(shots, 0, 2);
    v->addWidget(shots);
    frames_empty_ = label("Nothing open yet", "framesEmpty", "empty-rail", rail);
    v->addWidget(frames_empty_);

    // Collections: the frames the clipping lane has marked.
    auto* collections = new QWidget(rail);
    collections->setObjectName("collections");
    auto* colv = column(collections, 0, 4);
    colv->addWidget(label("Collections", {}, "section"));
    const struct { const char* id; const char* dot; const char* text; } cols[] = {
        {"colHighlights", "dot-gold", "Clipped highlights"},
        {"colShadows", "dot-violet", "Crushed shadows"},
        {"colDelivered", "dot-ok", "Delivered"}};
    for (const auto& c : cols) {
        auto* r = styled({}, "collection");
        auto* rh = new QHBoxLayout(r);
        rh->setContentsMargins(8, 5, 8, 5);
        rh->setSpacing(10);
        auto* dot = label({}, {}, c.dot, r);
        dot->setFixedSize(8, 8);
        rh->addWidget(dot, 0, Qt::AlignVCenter);
        rh->addWidget(label(c.text, {}, {}, r));
        rh->addStretch(1);
        rh->addWidget(label("0", c.id, "count", r));
        colv->addWidget(r);
    }
    v->addWidget(collections);
    // 1.2.6 (user feedback: "the left panel for shots should be a bin and media section, and we can
    // drag and drop from there to the viewer"): the Media panel (media_library.hpp) takes the
    // place of the open field, Shots and Collections. Those stay, hidden, for what still reads
    // them (the counts, the drop zone's state); the panel's Import, bins and smart bins do their work.
    {
        auto* legacy = new QWidget(rail);
        legacy->setObjectName("legacyShots");
        legacy->hide();
        auto* lv = column(legacy, 0, 0);
        for (QWidget* w : std::initializer_list<QWidget*>{seq, shots_head, dz, shots, frames_empty_, collections}) {
            v->removeWidget(w);
            w->setParent(legacy);
            lv->addWidget(w);
        }
        v->addWidget(legacy);
        build_media_panel(v, v->indexOf(legacy));
        // 1.5 final (second design audit): the sidebar as Photos has it, unless the artist chose the full panel.
        if (media_panel_) media_panel_->set_sidebar(QSettings().value(QStringLiteral("media/sidebar"), true).toBool());
    }

    // The probe, as a card.
    auto* probe = styled("probePanelWrap", "probepanel");
    probe->hide();   // 1.2.6: shown while Probe is on
    auto* pv = column(probe, 0, 0);
    pv->setContentsMargins(12, 10, 12, 10);
    auto* phead = new QWidget(probe);
    auto* phh = new QHBoxLayout(phead);
    phh->setContentsMargins(0, 0, 0, 4);
    phh->addWidget(label("Probe", {}, "card-head"));
    phh->addStretch(1);
    phh->addWidget(label("\u2014", "probeXY", {}, phead));
    pv->addWidget(phead);
    auto* body = styled("probePanel", "pbody");
    auto* bv = column(body, 0, 0);
    auto* nits = new QWidget(body);
    auto* nh = new QHBoxLayout(nits);
    nh->setContentsMargins(0, 0, 0, 0);
    nh->setSpacing(5);
    auto* nit = label("\u2014", "probeNits", "pnit", nits);
    nit->setProperty("state", "idle");
    nh->addWidget(nit, 0, Qt::AlignBottom);
    auto* unit = label("nits", "probeNitsUnit", "pnit-unit", nits);
    unit->hide();
    nh->addWidget(unit, 0, Qt::AlignBottom);
    nh->addStretch(1);
    bv->addWidget(nits);
    auto* delta = label("pick a pixel with Probe, or hold Alt", "probeDelta", "pdelta", body);
    delta->setProperty("state", "idle");
    delta->setWordWrap(true);
    bv->addWidget(delta);
    bv->addSpacing(4);
    for (const auto& [k, id] : std::vector<std::pair<QString, QString>>{
             {"Source", "probeSrc"}, {"Baseline", "probeBase"}, {"RUDRA", "probeModel"}, {"Masks", "probeMask"}})
        bv->addWidget(row(k, label("\u2014", id, "value")));
    pv->addWidget(body);
    v->addWidget(probe);

    // The model card. 1.5 final (design audit): status, not a card: one quiet line at the foot of the sidebar.
    // 1.5 final (second audit): a quiet card at the foot of the sidebar: "Model", and what renders the shot.
    auto* model = styled("modelCard", "model-card");
    auto* mv = new QVBoxLayout(model);
    mv->setContentsMargins(12, 10, 12, 10);
    mv->setSpacing(2);
    auto* mhead = label("Model", "modelCardHead", "model-card-head", model);
    mv->addWidget(mhead);
    ckpt_ = label("no model", "ckpt", "note", model);
    ckpt_->setToolTip("The learned model: File > Model packages\u2026 Without one, RUDRA rebuilds the highlights analytically.");
    ckpt_->setWordWrap(true);
    mv->addWidget(ckpt_);
    auto* mstate = label("File > Model packages\u2026", "modelCardState", {}, model);
    mstate->hide();
    mv->addWidget(mstate);
    v->addWidget(model);
    return rail;
}

QWidget* MainWindow::build_centre(bool with_viewer) {
    auto* centre = styled("centre", "centre");
    auto* v = column(centre);
    auto* strip = styled("studioViewerHeader");
    auto* header = new QHBoxLayout(strip);
    header->setContentsMargins(16,0,16,0);
    strip->setFixedHeight(44);
    strip->hide();
    v->addWidget(strip);

    // ── over the picture: the HDR badge, the compare bar, the MaxCLL badge ──
    // (a strip on the surround: widgets cannot float over the viewer's own
    // swapchain window on every platform)
    auto* tools = styled("viewerTools", "vtools");
    // 18 Nov 2026 (1.2.6, user feedback: text cut off on a 1080p screen): 52 px when the row
    // fits; when the column is narrow (1920 x 1080 at 125 %, the scopes open) the view
    // controls wrap onto a second line and the strip grows, instead of each button being
    // squeezed under its own text ("Defip ang ent ...").
    tools->setMinimumHeight(52);
    auto* th = new QGridLayout(tools);   // 1.2.6: StripFit puts the three in one row or two
    th->setContentsMargins(16, 7, 16, 7);   // 7 + 38 + 7: the board's 52 on one row
    th->setHorizontalSpacing(10);
    th->setVerticalSpacing(6);
    th->setColumnStretch(0, 1);
    th->setColumnStretch(2, 1);
    auto* hdr = styled("hdrBadge", "badge");
    hdr->setFixedHeight(26);
    hdr->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);   // 1.2.6: never cut ("display not m")
    auto* hh = new QHBoxLayout(hdr);
    hh->setContentsMargins(12, 0, 12, 0);
    hh->setSpacing(7);
    auto* dot = label({}, "hdrDot", "dot", hdr);
    dot->setFixedSize(7, 7);
    dot->setProperty("state", "sdr");
    hh->addWidget(dot, 0, Qt::AlignVCenter);
    hh->addWidget(label("SDR", "hdrBadgeText", {}, hdr));
    hh->addWidget(label("display not measured", "hdrBadgeSub", {}, hdr));
    // Badges in two equal sides, so the compare bar sits in the middle.
    auto* left = new QWidget(tools);
    auto* lh = new QHBoxLayout(left);
    lh->setContentsMargins(0, 0, 0, 0);
    lh->addWidget(hdr);
    lh->addStretch(1);
    left->setParent(tools);

    auto* hud = styled("hud");
    hud->setMinimumHeight(38);
    auto* hudh = new FlowLayout(hud, 8, 4);   // 1.2.6: wraps, never squeezes a button under its text
    hudh->setContentsMargins(5, 4, 5, 4);
    // Simple's viewer bar (29 Oct 2026): the hint and one View menu in place of the compare controls.
    hold_hint_ = label("Hold B for the original SDR", "holdHint", "vstatic", hud);
    hold_hint_->setToolTip("Hold B to see the SDR you opened; let go for the HDR");
    hold_hint_->hide();
    hudh->addWidget(hold_hint_);
    view_menu_btn_ = new QPushButton("View \u25be", hud);
    view_menu_btn_->setObjectName("viewMenuBtn");
    view_menu_btn_->setToolTip("What the viewer shows: the HDR, the original SDR, a wipe, what changed, false colour");
    view_menu_btn_->hide();
    hudh->addWidget(view_menu_btn_);
    view_mode_ = new Seg("viewMode", {{"model", "RUDRA"}, {"baseline", "Baseline"}, {"#wipeBtn", "Wipe"}}, hud, false);
    view_mode_->button("model")->setToolTip("The reconstruction (1)");
    view_mode_->button("baseline")->setToolTip("The analytic baseline (2)");
    view_mode_->button("#wipeBtn")->setToolTip("Wipe: baseline left, RUDRA right (W)");
    view_mode_->clicked = [this](const QString& k) {
        if (k == "#wipeBtn") run("wipe");
        else session_.set_show(k.toStdString());
    };
    hudh->addWidget(view_mode_);
    changes_btn_ = new QPushButton("Changes", hud);
    changes_btn_->setObjectName("changesBtn");
    changes_btn_->setCheckable(true);
    changes_btn_->setToolTip("Tint what RUDRA changed: amber brighter, blue darker than the baseline");
    connect(changes_btn_, &QPushButton::clicked, this, [this] { session_.toggle_changes(); });
    hudh->addWidget(changes_btn_);
    invented_btn_ = new QPushButton("Invented", hud);
    invented_btn_->setObjectName("inventedBtn");
    invented_btn_->setCheckable(true);
    invented_btn_->setToolTip("Invented-pixel map: magenta where RUDRA made up values the SDR clipped or crushed, "
                              "cyan where it reinterpreted SDR detail");
    connect(invented_btn_, &QPushButton::clicked, this,
            [this] { session_.set_view_layer(session_.view_layer == 3 ? 0 : 3); });
    hudh->addWidget(invented_btn_);
    hudh->addWidget(styled({}, "hud-sep"));
    view_layer_ = new Seg("viewLayer", {{"0", "Image"}, {"1", "False colour"}, {"2", "Difference"}}, hud);
    view_layer_->button("0")->setToolTip("The composed picture");
    view_layer_->button("1")->setToolTip("Luminance zones, in nits");
    view_layer_->button("2")->setToolTip("What the network changed, and where it did not");
    view_layer_->clicked = [this](const QString& k) { session_.set_view_layer(k.toInt()); };
    hudh->addWidget(view_layer_);
    hudh->addWidget(styled({}, "hud-sep"));
    // 1.2.6: "1:1", not a second "100%" beside the zoom readout that says the zoom
    zoom_seg_ = new Seg("zoomSeg", {{"fit", "Fit"}, {"actual", "1:1"}}, hud);
    zoom_seg_->button("fit")->setToolTip("The whole frame in the viewer (double-click the picture)");
    zoom_seg_->button("actual")->setToolTip("One image pixel to one screen pixel (100 %)");
    zoom_seg_->clicked = [this](const QString& k) { run(k == "actual" ? "zoom-actual" : "zoom-fit"); };
    hudh->addWidget(zoom_seg_);
    zoom_val_ = label("100%", "zoomVal", "vstatic", hud);
    zoom_val_->setToolTip("Scroll to zoom, middle-drag to pan, double-click to fit");
    hudh->addWidget(zoom_val_);
    scopes_btn_ = new QPushButton("Scopes", hud);
    scopes_btn_->setObjectName("scopesBtn");
    scopes_btn_->setCheckable(true);
    scopes_btn_->setToolTip("Show or hide the scopes beside the viewer: waveform, histogram, vectorscope, RGB parade");
    connect(scopes_btn_, &QPushButton::clicked, this, [this] {
        if (workspace_ == "simple") {   // Simple: shown on Check, hidden elsewhere, unless the button says otherwise
            simple_scopes_ = !scopes_wanted();
            sync_ui();
        } else {
            run("scopes");
        }
    });
    hudh->addWidget(scopes_btn_);
    guide_btn_ = new QPushButton("Guides", hud);
    guide_btn_->setObjectName("guideBtn");
    guide_btn_->setCheckable(true);
    guide_btn_->setToolTip("Framing guides, 90% and 80%");
    connect(guide_btn_, &QPushButton::clicked, this, [this](bool on) {
        guides_on_ = on;
#ifdef RUDRA_APP_VIEWER
        if (viewer_) {
            auto g = viewer_->guides();
            g.action_safe = g.title_safe = on;
            viewer_->set_guides(g);
        }
#endif
        sync_checks();
    });
    hudh->addWidget(guide_btn_);
    hud->setParent(tools);
    auto* right = new QWidget(tools);
    auto* rh = new QHBoxLayout(right);
    rh->setContentsMargins(0, 0, 0, 0);
    rh->addStretch(1);
    auto* cll = styled("cllBadgeWrap", "badge");
    cll->setFixedHeight(26);
    cll->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    auto* ch = new QHBoxLayout(cll);
    ch->setContentsMargins(12, 0, 12, 0);
    ch->addWidget(label("MaxCLL \u2014", "cllBadge", {}, cll));
    rh->addWidget(cll);
    tools->installEventFilter(new StripFit(tools, th, left, hud, right));
    v->addWidget(tools);

    // ── the compare line: what RUDRA changed, and how much of it this view shows ──
    compare_bar_ = styled("compareBar");
    compare_bar_->setFixedHeight(24);
    auto* cb = new QHBoxLayout(compare_bar_);
    cb->setContentsMargins(16, 0, 16, 4);
    cb->setSpacing(10);
    cb->addStretch(1);
    compare_line_ = label({}, "compareLine", {}, compare_bar_);
    cb->addWidget(compare_line_);
    compare_fit_ = new QPushButton(compare_bar_);
    compare_fit_->setObjectName("compareFit");
    compare_fit_->setToolTip("Raise the view peak so the change is not clipped away (the master is unchanged)");
    compare_fit_->hide();
    connect(compare_fit_, &QPushButton::clicked, this, [this] { session_.peak_input(compare_fit_ev_); });
    cb->addWidget(compare_fit_);
    cb->addStretch(1);
    compare_line_->setText(" ");
    v->addWidget(compare_bar_);

    // ── the viewer ──
    // The viewer's box (the Pro boards' frame) holds, since view revision 6,
    // the viewer toolbar over the picture: the frame keeps its geometry.
    auto* viewer_box = new QWidget(centre);
    viewer_box->setObjectName("viewer");
    auto* vbox = new QVBoxLayout(viewer_box);
    vbox->setContentsMargins(0, 0, 0, 0);
    vbox->setSpacing(0);
    build_viewer_toolbar(vbox, viewer_box);
    // 21 Nov 2026: no AI fill prompt bar over the picture any more; its controls are Reconstruct's AI
    // generation card, and the viewer keeps one AI fill button (build_viewer_popovers).
    viewer_stack_ = new QStackedWidget(viewer_box);
    viewer_stack_->setObjectName("viewerStack");
    auto* empty = new QWidget(viewer_stack_);
    empty->setObjectName("empty");
    auto* ev = column(empty, 0, 6);
    ev->addStretch(1);
    auto* empty_full = new QWidget(empty);
    empty_full->setObjectName("emptyFull");
    auto* efv = column(empty_full, 0, 6);
    efv->addWidget(label("Drop an SDR frame or movie", {}, "empty-b"), 0, Qt::AlignHCenter);
    // 16 Nov 2026 (1.2.5): movies open too (open_paths), as Simple's empty viewer already said.
    efv->addWidget(label("A video (MP4, MOV, MKV\u2026), an image or an image sequence", {}, "empty-t"), 0, Qt::AlignHCenter);
    ev->addWidget(empty_full, 0, Qt::AlignHCenter);
    {   // Simple's empty viewer (29 Oct 2026): one target, a button, the recent shots.
        auto* es = styled("emptySimple", "empty-target");
        es->setFixedWidth(440);
        auto* esv = column(es, 28, 10);
        esv->addWidget(label("Open a shot", "emptyTitle", "empty-title", es), 0, Qt::AlignHCenter);
        auto* sub = label("Drop a video, an image or an image sequence here", "emptySub", "empty-t", es);
        sub->setAlignment(Qt::AlignHCenter);
        sub->setWordWrap(true);
        esv->addWidget(sub);
        auto* choose = new QPushButton("Choose\u2026", es);
        choose->setObjectName("emptyChoose");
        choose->setProperty("role", "primary");
        choose->setMinimumWidth(140);
        connect(choose, &QPushButton::clicked, this, [this] { run("open"); });
        esv->addWidget(choose, 0, Qt::AlignHCenter);
        esv->addSpacing(8);
        auto* recent = new QWidget(es);
        recent->setObjectName("emptyRecent");
        column(recent, 0, 2);
        esv->addWidget(recent);
        auto* none = label("Your recent shots will appear here.", "emptyRecentNone", "empty-t", es);
        none->setAlignment(Qt::AlignHCenter);
        esv->addWidget(none);
        es->hide();
        ev->addWidget(es, 0, Qt::AlignHCenter);
    }
    ev->addStretch(1);
    viewer_stack_->addWidget(empty);
#ifdef RUDRA_APP_VIEWER
    if (with_viewer) {
        viewer_ = new ViewerWindow();
        auto* container = QWidget::createWindowContainer(viewer_, viewer_stack_);
        container->setObjectName("viewerHost");
        container->setFocusPolicy(Qt::StrongFocus);
        viewer_stack_->addWidget(container);
    }
#else
    (void)with_viewer;
#endif
    // 1.5 (4 Dec 2026): the pixel check, a page of its own (a native viewer window would cover any widget over it).
    pixel_scan_ = new PixelScanView(viewer_stack_);
    viewer_stack_->addWidget(pixel_scan_);
    pixel_scan_->closed = [this] { close_pixel_scan(); };
    pixel_scan_->clean_requested = [this] {
        // 1.5 final: the check comes back after the clean, Before | After on this frame (maybe_show_clean_compare)
        clean_before_frame_ = pixel_scan_->frame();
        clean_before_index_ = current_;
        clean_compare_pending_ = !shot_clean_sidecar().has_value();
        clean_compression();
    };
    pixel_scan_->stop_requested = [this] { stop_clean_compression(); };   // 5 Dec 2026: Stop cleaning on the card
    pixel_scan_->strength_changed = [this](const QString& id) {   // the Source card's Shadows picker is the same setting
        if (auto* c = findChild<QComboBox*>("sourceShadowClean")) c->setCurrentIndex(std::max(0, c->findData(id)));
    };
    // 1.5 final: the dead pixel fixer, a page of its own beside it.
    dead_view_ = new DeadPixelView(viewer_stack_);
    viewer_stack_->addWidget(dead_view_);
    dead_view_->closed = [this] { close_dead_pixels(); };
    dead_view_->fix_changed = [this](bool on) { set_dead_pixel_fix(on); };
    dead_view_->pixels_changed = [this](const std::vector<DeadPixel>& px) {   // 5 Dec 2026: a spot added by hand
        dead_found_ = px;
        dead_read_shot_ = dead_pixel_shot();
        dead_crowded_ = false;
        if (dead_src_w_ <= 0 || dead_src_h_ <= 0) dead_src_w_ = dead_view_->source_width(), dead_src_h_ = dead_view_->source_height();
        sync_dead_pixel_status();
    };
    // 1.5 final (board A, approved 4 Dec 2026): the live compression check, a page of its own after the others.
    live_scan_ = new LiveScanView(viewer_stack_);
    viewer_stack_->addWidget(live_scan_);
    live_scan_->closed = [this] { close_live_scan(); };
    live_scan_->clean_requested = [this] {
        live_compare_pending_ = !shot_clean_sidecar().has_value();
        clean_compression();
        live_scan_->set_cleaning(cleaning_ || clean_measuring_);
    };
    live_scan_->stop_requested = [this] { stop_clean_compression(); };
    live_scan_->strength_changed = [this](const QString& id) {   // the Source card's Shadows picker is the same setting
        if (auto* c = findChild<QComboBox*>("sourceShadowClean")) c->setCurrentIndex(std::max(0, c->findData(id)));
    };
    live_scan_->inspect_requested = [this] {   // the frame on screen in the single-frame check (block inspector)
        const QImage img = live_scan_->current_codes();
        if (img.isNull() || !pixel_scan_) return;
        pixel_scan_back_ = viewer_stack_->indexOf(live_scan_);
        pixel_scan_->start(img, QStringLiteral("%1, frame %2").arg(live_scan_->title()).arg(live_scan_->current_frame() + 1), 0.0);
        viewer_stack_->setCurrentWidget(pixel_scan_);
    };
    vbox->addWidget(viewer_stack_, 1);
    {   // 1.5 final (second design audit): the viewer's pill, centred under the picture (a widget cannot float over
        // the viewer's own swapchain window on every platform, so it sits on the surround, just below).
        class PillRow final : public QWidget {
        public:
            using QWidget::QWidget;
            QLabel* exposure = nullptr;
            QWidget* pill = nullptr;
            bool compact = false;
            void resizeEvent(QResizeEvent* e) override {
                QWidget::resizeEvent(e);
                // The numeric EV readout stays visible when the scopes narrow the viewer.
                if (exposure) exposure->setVisible(width() >= 530);
                if (pill && compact != (width() < 475)) {
                    compact = width() < 475;
                    pill->setStyleSheet(compact
                        ? QStringLiteral("QPushButton[role=pill-mode] { padding: 0 5px; } "
                                         "QPushButton#pillMore, QPushButton#pillEvReset { padding: 0; }")
                        : QStringLiteral("QPushButton#pillEvReset { padding: 0; }"));
                }
            }
        };
        auto* pill_row = new PillRow(viewer_box);
        pill_row->setObjectName("viewerPillRow");
        auto* pr = new QHBoxLayout(pill_row);
        pr->setContentsMargins(0, 8, 0, 10);
        pr->addStretch(1);
        viewer_pill_ = new QWidget(pill_row);
        viewer_pill_->setObjectName("viewerPill");
        viewer_pill_->setAttribute(Qt::WA_StyledBackground, true);
        viewer_pill_->setStyleSheet(QStringLiteral("QPushButton#pillEvReset { padding: 0; }"));
        auto* ph = new QHBoxLayout(viewer_pill_);
        ph->setContentsMargins(5, 5, 5, 5);
        ph->setSpacing(4);
        auto mode = [this, ph](const char* id, const QString& text, const QString& tip) {
            auto* b = new QPushButton(text, viewer_pill_);
            b->setObjectName(QString::fromLatin1(id));
            b->setProperty("role", "pill-mode");
            b->setCheckable(true);
            b->setToolTip(tip);
            b->setFocusPolicy(Qt::NoFocus);
            b->setFixedHeight(28);
            ph->addWidget(b);
            return b;
        };
        pill_wipe_ = mode("pillWipe", QStringLiteral("Wipe"), QStringLiteral("The original SDR on the left (plain, at 203 nits: nothing lifted), RUDRA's HDR on the right; drag the line (W)"));
        pill_sdr_ = mode("pillSdr", QStringLiteral("SDR"), QStringLiteral("The original SDR, as it was opened, at 203 nits (hold B for a moment's look)"));
        pill_hdr_ = mode("pillHdr", QStringLiteral("HDR"), QStringLiteral("RUDRA's HDR, the whole frame (1)"));
        connect(pill_wipe_, &QPushButton::clicked, this, [this] {
            if (session_.wipe) session_.set_show("model");
            else session_.set_wipe_sources("sdr_203", "model");   // 10 Dec 2026: the plain SDR at 203 nits
        });
        connect(pill_sdr_, &QPushButton::clicked, this, [this] { session_.set_show("sdr_203"); });
        connect(pill_hdr_, &QPushButton::clicked, this, [this] { session_.set_show("model"); });
        auto* sep = new QWidget(viewer_pill_);
        sep->setProperty("role", "pill-sep");
        sep->setFixedSize(1, 18);
        ph->addSpacing(4);
        ph->addWidget(sep);
        ph->addSpacing(4);
        auto* ev_word = new QLabel(QStringLiteral("Exposure"), viewer_pill_);
        pill_row->pill = viewer_pill_;
        pill_row->exposure = ev_word;
        ev_word->setProperty("role", "pill-word");
        ph->addWidget(ev_word);
        pill_ev_ = new QSlider(Qt::Horizontal, viewer_pill_);
        pill_ev_->setObjectName("pillEv");
        pill_ev_->setRange(-60, 60);   // tenths of a stop
        pill_ev_->setMinimumWidth(48);
        pill_ev_->setMaximumWidth(120);
        pill_ev_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        pill_ev_->setFocusPolicy(Qt::NoFocus);
        pill_ev_->setToolTip(QStringLiteral("View exposure, only what you see: never in the master (Alt+[ and Alt+], Alt+0 resets). "
                                            "Double-click the value for 0"));
        connect(pill_ev_, &QSlider::valueChanged, this, [this](int n) { session_.set_view_ev(n / 10.0); });
        ph->addWidget(pill_ev_);
        pill_ev_val_ = new QLabel(QStringLiteral("0.0 EV"), viewer_pill_);
        pill_ev_val_->setObjectName("pillEvValue");
        pill_ev_val_->setProperty("role", "pill-value");
        pill_ev_val_->setFixedWidth(52);
        ph->addWidget(pill_ev_val_);
        // 1.5 final (Ahmed, 5 Dec 2026): Exposure back to 0 in one click, shown while it is not 0 (Alt+0 too)
        pill_reset_ = new QPushButton(QStringLiteral("\u21ba"), viewer_pill_);
        pill_reset_->setObjectName("pillEvReset");
        pill_reset_->setProperty("role", "pill-mode");
        pill_reset_->setFixedSize(28, 28);
        pill_reset_->setFocusPolicy(Qt::NoFocus);
        pill_reset_->setToolTip(QStringLiteral("Exposure back to 0.0 EV (Alt+0)"));
        connect(pill_reset_, &QPushButton::clicked, this, [this] { session_.set_view_ev(0.0); });
        ph->addWidget(pill_reset_);
        auto* sep2 = new QWidget(viewer_pill_);
        sep2->setProperty("role", "pill-sep");
        sep2->setFixedSize(1, 18);
        ph->addSpacing(2);
        ph->addWidget(sep2);
        ph->addSpacing(2);
        // and the scopes, in sight (Window > Scopes, S)
        pill_scopes_ = new QPushButton(QStringLiteral("Scopes"), viewer_pill_);
        pill_scopes_->setObjectName("pillScopes");
        pill_scopes_->setProperty("role", "pill-mode");
        pill_scopes_->setCheckable(true);
        pill_scopes_->setFixedHeight(28);
        pill_scopes_->setFocusPolicy(Qt::NoFocus);
        pill_scopes_->setToolTip(QStringLiteral("Waveform, histogram, vectorscope and RGB parade beside the viewer (S)"));
        connect(pill_scopes_, &QPushButton::clicked, this, [this] { run("scopes"); });
        ph->addWidget(pill_scopes_);
        pill_more_ = new QPushButton(QStringLiteral("…"), viewer_pill_);
        pill_more_->setObjectName("pillMore");
        pill_more_->setProperty("role", "pill-mode");
        pill_more_->setCheckable(true);
        pill_more_->setFixedSize(30, 28);
        pill_more_->setFocusPolicy(Qt::NoFocus);
        pill_more_->setToolTip(QStringLiteral("Every viewer control: RUDRA or Baseline, the overlays, the A | B sources, gamma, "
                                              "the colour view, Fit and 1:1, Scopes (View > All viewer controls)"));
        connect(pill_more_, &QPushButton::clicked, this, [this](bool on) { set_viewer_all_controls(on); });
        ph->addWidget(pill_more_);
        pr->addWidget(viewer_pill_);
        pr->addStretch(1);
        vbox->addWidget(pill_row);
        viewer_all_controls_ = QSettings().value(QStringLiteral("viewer/allControls"), false).toBool();
    }
    v->addWidget(viewer_box, 1);
    v->addWidget(build_pipe());

    // ── the timeline ── (1.5, 4 Dec 2026: the compact viewer timeline, direction A of the mockups)
    auto* transport = styled("transport", "transport");
    transport->setFixedHeight(kTimelineHeight);
    auto* tv = column(transport, 0, 8);
    tv->setContentsMargins(16, 10, 16, 10);
    auto* top = new QWidget(transport);
    top->setObjectName("timelineBar");
    auto* trh = new QHBoxLayout(top);
    trh->setContentsMargins(0, 0, 0, 0);
    trh->setSpacing(12);
    auto* seg = new QWidget(top);
    auto* sgh = new QHBoxLayout(seg);
    sgh->setContentsMargins(0, 0, 0, 0);
    sgh->setSpacing(4);
    auto round_button = [seg, sgh](const char* id, const QString& glyph, const QString& tip) {
        auto* b = new QPushButton(glyph, seg);
        b->setObjectName(QString::fromLatin1(id));
        b->setProperty("role", "tl-round");
        b->setFixedSize(30, 30);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        sgh->addWidget(b);
        return b;
    };
    auto* go_in = round_button("timelineGoIn", QStringLiteral("⏮"), QStringLiteral("Go to the in point (Home)"));
    btn_prev_ = new IconButton("btnPrev", IconButton::Glyph::Prev, "Previous frame (Left)", seg);
    btn_play_ = new IconButton("btnPlay", IconButton::Glyph::Play, "Play (Space, or L)", seg);
    btn_next_ = new IconButton("btnNext", IconButton::Glyph::Next, "Next frame (Right)", seg);
    for (auto* b : {btn_prev_, btn_play_, btn_next_}) {
        b->setFixedSize(30, 30);
        b->setProperty("role", "tbtn");
        sgh->addWidget(b);
    }
    auto* go_out = round_button("timelineGoOut", QStringLiteral("⏭"), QStringLiteral("Go to the out point (End)"));
    connect(btn_prev_, &QToolButton::clicked, this, [this] {
        play_.stop();
        run("prev");
    });
    connect(btn_next_, &QToolButton::clicked, this, [this] {
        play_.stop();
        run("next");
    });
    connect(btn_play_, &QToolButton::clicked, this, [this] { run("play"); });
    auto go_to = [this](bool to_in) {
        if (frames_.empty()) return;
        halt_playback();
        tl_stop_reverse();
        const int n = int(frames_.size());
        step_to(to_in ? std::max(0, scrub_->in_point()) : (scrub_->out_point() >= 0 ? scrub_->out_point() : n - 1));
    };
    connect(go_in, &QPushButton::clicked, this, [go_to] { go_to(true); });
    connect(go_out, &QPushButton::clicked, this, [go_to] { go_to(false); });
    trh->addWidget(seg);
    tc_ = label("01:00:00:00", "tc", "tc", top);
    trh->addWidget(tc_);
    tl_pos_ = label(QString(), "timelinePosition", "tl-pos", top);
    trh->addWidget(tl_pos_);
    tl_count_ = label(QString(), "timelineCount", "tl-count", top);   // 1.5 final: Full's strip, after the filmstrip
    tl_count_->setToolTip(QStringLiteral("The frame on screen, of the shot's frames"));
    tl_count_->hide();
    trh->addWidget(tl_count_);
    tl_shuttle_ = new ShuttleMeter(top);
    trh->addWidget(tl_shuttle_);
    src_info_ = label("—", "srcInfo", "srcinfo", top);   // Simple: the shot's name and frame
    trh->addWidget(src_info_);
    trh->addStretch(1);
    // 1.5 final (approved mockup p18): Simple's strip says its keys on the right.
    tl_hints_ = label(QStringLiteral("Space play \u00b7 Tab full screen \u00b7 S scopes \u00b7 \u2190 \u2192 a frame"),
                      "timelineHints", "tl-hints", top);
    tl_hints_->setToolTip(QStringLiteral("Help > Keyboard shortcuts lists them all"));
    trh->addWidget(tl_hints_);
    auto tl_button = [top, trh](const char* id, const QString& text, const QString& tip, const char* role = "tl-btn") {
        auto* b = new QPushButton(text, top);
        b->setObjectName(QString::fromLatin1(id));
        b->setProperty("role", role);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        trh->addWidget(b);
        return b;
    };
    tl_in_btn_ = tl_button("timelineMarkIn", QStringLiteral("I  —"), QStringLiteral("Mark in at the playhead (I)"), "tl-chip");
    tl_out_btn_ = tl_button("timelineMarkOut", QStringLiteral("O  —"), QStringLiteral("Mark out at the playhead (O, with the timeline focused)"), "tl-chip");
    tl_inout_ = label(QString(), "timelineInOut", "tl-inout", top);
    trh->addWidget(tl_inout_);
    tl_loop_ = tl_button("timelineLoop", QStringLiteral("↻  Loop"), QStringLiteral("Play loops between in and out (the whole shot without them)"));
    tl_loop_->setCheckable(true);
    tl_loop_->setChecked(QSettings().value(QStringLiteral("timeline/loop"), true).toBool());
    connect(tl_in_btn_, &QPushButton::clicked, this, [this] { tl_mark_in(current_); });
    connect(tl_out_btn_, &QPushButton::clicked, this, [this] { tl_mark_out(current_); });
    connect(tl_loop_, &QPushButton::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("timeline/loop"), on); });
    auto* zoom_word = label(QStringLiteral("Zoom"), "timelineZoomLabel", "note", top);
    trh->addWidget(zoom_word);
    tl_zoom_ = new QSlider(Qt::Horizontal, top);
    tl_zoom_->setObjectName("timelineZoom");
    tl_zoom_->setRange(0, 100);
    tl_zoom_->setFixedWidth(90);
    tl_zoom_->setFocusPolicy(Qt::NoFocus);
    tl_zoom_->setToolTip(QStringLiteral("Zoom: the whole shot on the left, a few frames on the right (Ctrl+wheel on the timeline)"));
    trh->addWidget(tl_zoom_);
    auto* zfit = tl_button("timelineFit", QStringLiteral("Fit"), QStringLiteral("The whole shot (Shift+Z)"), "tl-fit");
    seg->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    tc_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    top->installEventFilter(new TimelineBarFit(top, {{tl_pos_, 1040}, {tl_inout_, 900}, {tl_shuttle_, 760}}));   // 1.5 final: zoom is Ctrl+wheel and Fit
    tv->addWidget(top);
    scrub_ = new ScrubBar(transport);
    tv->addWidget(scrub_, 1);
    // the key: each lane's switch, and the markers' count
    {
        auto* key = new QWidget(transport);
        key->setObjectName("timelineKey");
        auto* kh = new QHBoxLayout(key);
        kh->setContentsMargins(0, 0, 0, 0);
        kh->setSpacing(10);
        const int shown = QSettings().value(QStringLiteral("timeline/lanes"), 15).toInt();
        struct K {
            ScrubBar::Flag f;
            const char* id;
            const char* text;
            const char* colour;
        };
        for (const K& k : {K{ScrubBar::Highlights, "timelineKeyClipped", "Clipped highlights", "gold"},   // theme tokens
                           K{ScrubBar::Shadows, "timelineKeyCrushed", "Crushed shadows", "accent"},
                           K{ScrubBar::AiFill, "timelineKeyFill", "AI fill", "violet"},
                           K{ScrubBar::Cached, "timelineKeyCache", "Cached (RAM \u00b7 disk)", "ok"}}) {
            scrub_->set_lane_visible(k.f, (shown & k.f) != 0);
            QPixmap sw(10, 4);
            sw.fill(Qt::transparent);
            {
                QPainter sp(&sw);
                sp.setRenderHint(QPainter::Antialiasing);
                sp.setPen(Qt::NoPen);
                sp.setBrush(theme_colour(QLatin1String(k.colour)));
                sp.drawRoundedRect(QRectF(0, 0, 10, 4), 2, 2);
            }
            auto* b = new QPushButton(QIcon(sw), QString::fromUtf8(k.text), key);
            b->setIconSize(QSize(10, 4));
            b->setObjectName(QString::fromLatin1(k.id));
            b->setProperty("role", "tl-key");
            b->setCheckable(true);
            b->setChecked((shown & k.f) != 0);
            b->setFocusPolicy(Qt::NoFocus);
            b->setToolTip(QStringLiteral("Show or hide the %1 lane").arg(QString::fromUtf8(k.text).toLower()));
            const ScrubBar::Flag f = k.f;
            connect(b, &QPushButton::toggled, this, [this, f](bool on) {
                scrub_->set_lane_visible(f, on);
                int m = 0;
                for (auto g : {ScrubBar::Highlights, ScrubBar::Shadows, ScrubBar::AiFill, ScrubBar::Cached})
                    if (scrub_->lane_visible(g)) m |= g;
                QSettings().setValue(QStringLiteral("timeline/lanes"), m);
            });
            kh->addWidget(b);
        }
        kh->addStretch(1);
        // 1.5: the playback cache, RAM and disk; a click for its settings
        tl_cache_ = new QPushButton(key);
        tl_cache_->setObjectName("timelineCache");
        tl_cache_->setProperty("role", "tl-cache");
        tl_cache_->setFocusPolicy(Qt::NoFocus);
        tl_cache_->setToolTip(QStringLiteral("The playback cache: frames in RAM (solid green) and on disk (dim green). Click for its settings"));
        connect(tl_cache_, &QPushButton::clicked, this, [this] { open_cache_settings(); });
        kh->addWidget(tl_cache_);
        kh->addSpacing(12);
        tl_marker_count_ = label(QString(), "timelineMarkerCount", "note", key);
        kh->addWidget(tl_marker_count_);
        tv->addWidget(key);
    }
    // The zoom: the slider is log-scaled frames shown, the whole shot at 0.
    connect(tl_zoom_, &QSlider::valueChanged, this, [this](int v) {
        if (tl_zoom_syncing_ || scrub_->count() < 2) return;
        const double n = scrub_->count() - 1, least = std::min(n, 8.0);
        scrub_->set_zoom(n * std::pow(least / n, v / 100.0));
    });
    connect(zfit, &QPushButton::clicked, this, [this] { scrub_->fit(); });
    scrub_->view_changed = [this] {
        if (scrub_->count() < 2) return;
        const double n = scrub_->count() - 1, least = std::min(n, 8.0);
        const double t = least < n ? std::log(scrub_->frames_shown() / n) / std::log(least / n) : 0.0;
        tl_zoom_syncing_ = true;
        tl_zoom_->setValue(int(std::lround(std::clamp(t, 0.0, 1.0) * 100)));
        tl_zoom_syncing_ = false;
    };

    // 1.3.2 (user feedback: "move and see the frame we selected instead of waiting for the whole timeline to play"):
    // a click or drag stops every kind of playback (it stopped only the plain one, so the learned route's and the
    // headroom playback went on over the frame asked for), and while dragging only the playhead and the timecode
    // follow; the panels catch up when the button is let go.
    scrub_->seek = [this](double f) {
        if (frames_.size() < 2) return;
        halt_playback();
        tl_stop_reverse();
        scrubbing_ = true;
        step_to(int(std::lround(f * double(frames_.size() - 1))));
    };
    scrub_->released = [this] {
        if (!scrubbing_) return;
        scrubbing_ = false;
        sync_ui();
    };
    scrub_->mark_in = [this](int f) { tl_mark_in(f); };
    scrub_->mark_out = [this](int f) { tl_mark_out(f); };
    scrub_->clear_in_out = [this] { tl_set_in_out(-1, -1); };
    scrub_->in_out_dragged = [this](int a, int b) { tl_set_in_out(a, b); };
    scrub_->add_marker = [this](int f) { tl_add_marker(f, true); };
    scrub_->edit_marker = [this](int i) { tl_edit_marker(i); };
    scrub_->remove_marker = [this](int i) { tl_remove_marker(i); };
    scrub_->recolour_marker = [this](int i, QColor c) { tl_recolour_marker(i, c); };
    scrub_->key_pressed = [this](QKeyEvent* e) { return tl_key(e); };
    sync_timeline_bar();
    v->addWidget(transport);
    return centre;
}

QWidget* MainWindow::build_right_rail() {
    auto* rail = styled("railRight", "rail-right");
    rail->setFixedWidth(320);
    auto* rv = column(rail);
    auto* scroll = new QScrollArea(rail);
    scroll->setObjectName("railscroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* col = styled("railColumn");
    auto* v = column(col, 0, 12);
    v->setContentsMargins(14, 14, 14, 14);
    auto card = [](QWidget* parent, int pad = 12, int spacing = 12) {
        auto* c = styled({}, "card");
        c->setParent(parent);
        auto* cv = column(c, pad, spacing);
        // 1.5 final (6 Dec 2026, Ahmed: rows drawn over each other on Windows, in Calibrate and under the Source graph):
        // a card is never laid out shorter than what it holds. The pinned column's wrapped labels report their height
        // short, and the column then handed a card less than its rows need; with this the card's minimum is its rows'.
        if (!qEnvironmentVariableIsSet("RUDRA_NO_CARD_MIN")) cv->setSizeConstraint(QLayout::SetMinimumSize);
        return std::pair{c, cv};
    };

    // The tab's page: the three live in one column and only the tab's shows,
    // so the cards below follow its height.
    panels_ = styled("ipanels");
    panels_->setParent(col);
    auto* pages = column(panels_);

    // Reconstruct
    auto* rec = ctl();
    auto* recv = column(rec, 0, 12);
    // The learned ACES 2.0 master's trims (28 Oct 2026, core/aces_v2_trims.hpp):
    // shown while the viewer runs the model, the same in the viewer and the renders.
    {
        auto [tc, tcv] = card(rec, 12, 6);
        tc->setObjectName("acesTrimsCard");
        auto* head = new QWidget(tc);
        auto* hh = new QHBoxLayout(head);
        hh->setContentsMargins(0, 0, 0, 0);
        hh->addWidget(label("Learned ACES 2.0", "acesTrimsHead", "card-head"));
        hh->addStretch(1);
        auto* reset = new QPushButton("Reset", head);
        reset->setObjectName("acesTrimsReset");
        reset->setToolTip("Back to the model's own master: strength 100 %, saturation 100 %, no peak limit");
        connect(reset, &QPushButton::clicked, this, [this] { set_aces_trims({}); });
        hh->addWidget(reset);
        tcv->addWidget(head);
        // What the monitor is shown: the master's scene light, or an ACES 2.0 output in display light.
        tcv->addWidget(label("Monitor", {}, "note", tc));
        auto* mon = new Seg("acesMonitor", {{"scene", "Scene"}, {"hdr1000", "HDR 1000"}}, tc);
        mon->setToolTip("What the viewer shows: the master's scene light (RUDRA's view, to the view peak), or the ACES 2.0 "
                        "output a deliverable gets, HDR 1000 nits P3 D65 on Rec.2100 PQ, in "
                        "display light (an HDR swapchain shows the nits as they are)");
        mon->clicked = [this](const QString& k) { set_aces_monitor(k); };
        tcv->addWidget(mon);
        // What the SDR was made for: the model reads Rec.709 on BT.1886 (2.4).
        auto* sdrow = new QWidget(tc);
        sdrow->setObjectName("acesSourceDisplayRow");
        auto* sdv = column(sdrow, 0, 6);
        sdv->addWidget(label("Source display", {}, "note", sdrow));
        auto* sd = new Seg("acesSourceDisplay", {{"bt1886", "BT.1886 2.4"}, {"srgb", "sRGB"}, {"gamma22", "Gamma 2.2"}}, sdrow);
        sd->setToolTip("The display the SDR was mastered for. The model reads every frame as the ACES 2.0 SDR 100 nits "
                       "(Rec.709) output on a BT.1886 2.4 display; an sRGB or gamma 2.2 master is re-encoded to BT.1886 "
                       "code values first, so the same display light reaches the model. Broadcast Rec.709: BT.1886");
        sd->clicked = [this](const QString& k) { set_aces_source_display(k); };
        sdv->addWidget(sd);
        tcv->addWidget(sdrow);
        // 9 Nov 2026: the model inverts the ACES 2.0 SDR output exactly; on a grade made
        // another way (the Source panel's curve), bright areas parked just under white come
        // back far brighter and more saturated than they were. Say so, and point at the
        // analytic route (sync_aces_trims sets the text and shows it).
        auto* curve_note = new NoteLabel(aces_curve_note(), "acesCurveNote", "small", tc);
        curve_note->hide();
        tcv->addWidget(curve_note);
        // Reference stills: grab the frame, then compare it in the baseline's place.
        {
            auto* row = new QWidget(tc);
            row->setObjectName("refRow");
            auto* rh = new QHBoxLayout(row);
            rh->setContentsMargins(0, 4, 0, 0);
            rh->setSpacing(6);
            auto* grab = new QPushButton("Grab still", row);
            grab->setObjectName("refGrab");
            grab->setToolTip("Keep the frame on screen as a reference still (Ctrl+Alt+G)");
            connect(grab, &QPushButton::clicked, this, [this] { run("still-grab"); });
            auto* box = new QComboBox(row);
            box->setObjectName("refStills");
            box->setPlaceholderText("No still yet");   // 14 Nov 2026: it was an empty, unlabelled box
            box->setToolTip("The reference still to compare with");
            box->setEnabled(false);
            connect(box, &QComboBox::activated, this, [this](int i) { set_reference_compare(ref_compare_, i); });
            auto* cmp = new QPushButton("Compare", row);
            cmp->setObjectName("refCompare");
            cmp->setCheckable(true);
            cmp->setEnabled(false);
            cmp->setToolTip("Show the still in the baseline's place: Baseline, Wipe and B compare it with this frame (Ctrl+Alt+W)");
            connect(cmp, &QPushButton::toggled, this, [this](bool on) { set_reference_compare(on); });
            rh->addWidget(grab);
            rh->addWidget(box, 1);
            rh->addWidget(cmp);
            tcv->addWidget(row);
            auto* rn = label("", "refNote", "small", tc);
            rn->hide();
            tcv->addWidget(rn);
        }
        auto slider = [&](const char* id, const char* name, const char* unit, int lo, int hi, const char* tip) {
            auto* w = new QWidget(tc);
            w->setObjectName(QString(id) + "Row");
            w->setProperty("role", "slider");
            auto* sv = column(w, 0, 6);
            auto* top = new QWidget(w);
            auto* th = new QHBoxLayout(top);
            th->setContentsMargins(0, 0, 0, 0);
            th->setSpacing(4);
            th->addWidget(label(name, {}, "slider-lab"));
            th->addStretch(1);
            th->addWidget(label("", QString(id) + "Val", "slider-val"));
            th->addWidget(label(unit, {}, "unit"));
            sv->addWidget(top);
            auto* s = new QSlider(Qt::Horizontal, w);
            s->setObjectName(id);
            s->setRange(lo, hi);
            s->setToolTip(QString::fromUtf8(tip));
            s->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);   // 1.5 final: the card's whole width
            s->setMinimumWidth(120);
            w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            sv->addWidget(s);
            tcv->addWidget(w);
            return s;
        };
        auto* strength = slider("acesStrength", "Strength", "%", 0, 150,
                                "How far the master moves from the plain ACES inverse (0 %) to the model (100 %) or past it");
        auto* sat = slider("acesSaturation", "Highlight saturation", "%", 0, 200,
                           "The colour of the rebuilt pixels about their own luminance; the rest of the frame is untouched");
        auto* peak = slider("acesPeak", "Peak limit", "nits", 3, 41,
                            "A soft limit on the rebuilt pixels' brightness (rolls off from 75 % of it); far right is no limit");
        auto* expo = slider("acesExposure", "Exposure", "EV", -30, 30,
                            "The whole master up or down, in tenths of a stop (after the strength)");
        auto* con = slider("acesContrast", "Contrast", "%", 50, 150,
                           "About 18 % grey, on luminance: the hue stays (100 % = as the model made it)");
        auto changed = [this, strength, sat, peak, expo, con] {
            aces_v2::AcesTrims t;
            t.strength = strength->value() / 100.0;
            t.saturation = sat->value() / 100.0;
            t.peak_nits = peak->value() >= peak->maximum() ? 0.0 : peak->value() * 250.0;   // 750 .. 10000 by 250
            t.exposure_ev = expo->value() / 10.0;
            t.contrast = con->value() / 100.0;
            if (!(t == aces_trims_)) set_aces_trims(t);
        };
        for (auto* s : {strength, sat, peak, expo, con}) connect(s, &QSlider::valueChanged, this, changed);
        {   // Per shot: the trims are remembered with each shot; copy one shot's onto another.
            auto* row = new QWidget(tc);
            auto* rh = new QHBoxLayout(row);
            rh->setContentsMargins(0, 4, 0, 0);
            rh->setSpacing(6);
            auto* copy = new QPushButton("Copy trims", row);
            copy->setObjectName("acesTrimsCopy");
            copy->setToolTip("Keep this shot's trims to paste onto another shot (Queue: Apply puts them on the selected jobs)");
            connect(copy, &QPushButton::clicked, this, [this] { copy_aces_trims(); });
            auto* paste = new QPushButton("Paste", row);
            paste->setObjectName("acesTrimsPaste");
            paste->setEnabled(false);
            paste->setToolTip("The copied trims onto this shot");
            connect(paste, &QPushButton::clicked, this, [this] { paste_aces_trims(); });
            rh->addWidget(copy);
            rh->addWidget(paste);
            rh->addStretch(1);
            tcv->addWidget(row);
        }
        head->setToolTip(tr("Trims are saved per shot and applied to the viewer and exports."));
        tc->hide();   // until the viewer runs the learned model
        recv->addWidget(tc);
    }
    {   // Simple: what the Look page says before the learned model runs, and the way to everything else.
        auto* wait = label("", "lookWaiting", "small", rec);
        wait->setWordWrap(true);
        wait->hide();
        recv->addWidget(wait);
        auto* get = new QPushButton("Download the model\u2026", rec);
        get->setObjectName("lookDownload");
        get->setProperty("role", "primary");
        get->setToolTip("File > Model packages: download the learned ACES 2.0 model, checked before it is used");
        connect(get, &QPushButton::clicked, this, [this] { open_model_manager(); });
        get->hide();
        recv->addWidget(get, 0, Qt::AlignLeft);
        auto* adv = new QPushButton("Advanced \u2192", rec);
        adv->setObjectName("lookAdvanced");
        adv->setFlat(true);
        adv->setToolTip("Full: the analytic route, Source curves, calibration, region exposure and every option");
        connect(adv, &QPushButton::clicked, this, [this] { set_workspace("full"); });
        adv->hide();
        recv->addWidget(adv, 0, Qt::AlignLeft);
    }
    // Full's analytic reconstruction, under one parent so Simple hides it at once.
    auto* analytic = new QWidget(rec);
    analytic->setObjectName("recAnalytic");
    auto* anv = column(analytic, 0, 12);
    preview_tools_ = new Seg("previewTools", {{"light","Light"},{"source","Source"},{"repair","Repair"},{"glass","Glass"}},analytic);
    preview_tools_->setFixedHeight(32);
    preview_tools_->set_on("light");
    preview_tools_->clicked = [this](const QString& k) {
        preview_tools_->set_on(k);
        sync_preview_inspector();
    };
    preview_tools_->hide();
    anv->addWidget(preview_tools_);
    // Source (roadmap 3.1): the curve that made the SDR, before anything is
    // reconstructed from it. The baseline is its inverse; the masks and the
    // residual do not depend on it, so the picker runs no inference.
    anv->addWidget(label("Source", "recSourceTitle", "title", rec));
    {
        auto scard = card(rec, 12, 12);
        source_panel_ = new SourcePanel(scard.first);
        source_panel_->picked = [this](SourceCurve c) { session_.set_source(source_curve_id(c)); };
        source_panel_->try_curves = [this](double ev) { refresh_curve_strip(ev); };   // 1.5 row 45
        source_panel_->arm = [this](int slot) { arm_calibration(slot); };
        source_panel_->anchor_changed = [this](int slot, int code, double nits) {
            session_.set_calibration(slot, code, nits);
        };
        source_panel_->cleared = [this] { session_.clear_calibration(); };
        source_panel_->load_reference = [this] { load_reference({}); };
        source_panel_->reference_cleared = [this] { session_.clear_reference(); };
        source_panel_->check_compression = [this] { check_compression_visual(); };   // 1.3 (24 Nov 2026)
        source_panel_->stop_compression = [this] { stop_clean_compression(); };       // 5 Dec 2026
        source_panel_->shadow_clean_changed = [this] {   // 1.5: says how to apply it
            const QString pick = QSettings().value(QStringLiteral("clean/shadows"), QStringLiteral("auto")).toString();
            const bool cleaned = shot_clean_sidecar().has_value();
            compression_status(cleaned ? QStringLiteral("Shadow clean set to %1: Use the original, then Check compression, to clean "
                                                        "again with it").arg(pick)
                                       : QStringLiteral("Shadow clean set to %1: Check compression cleans with it").arg(pick),
                               QStringLiteral("warn"));
        };
        source_panel_->exr_input_picked = [this](ExrInput e) { set_exr_input(e); };   // 29 Nov 2026
        scard.second->addWidget(source_panel_);
        scard.first->setObjectName("recSourceCard");
        anv->addWidget(scard.first);
        auto* n0 = label("The baseline is the analytic inverse of this curve. Unknown is the ACES inverse every "
                         "master so far used. The masks and the residual are unchanged by the choice.",
                         {}, "note", rec);   // "note", not "note-p": the page's three note-p are compared in order
        n0->setWordWrap(true);
        notes_.push_back(n0);
        anv->addWidget(n0);
    }
    // 1.5 final (4 Dec 2026, design audit approved by Ahmed): Picture health, what is wrong with the file itself, each
    // with its one action: the codec's blocks in the shadows (the Source card's Check compression line, moved here) and
    // the camera sensor's stuck pixels (the dead pixel fixer).
    anv->addWidget(label("Picture health", "recHealthTitle", "title", rec));
    {
        auto hcard = card(rec, 12, 10);
        hcard.first->setObjectName("recHealthCard");
        if (auto* comp = source_panel_->findChild<QWidget*>("sourceCompression")) {
            comp->setParent(hcard.first);
            hcard.second->addWidget(comp);
        }
        auto* dead = new QWidget(hcard.first);
        dead->setObjectName("healthDeadRow");
        auto* dh = new QHBoxLayout(dead);
        dh->setContentsMargins(0, 4, 0, 0);
        dh->setSpacing(10);
        auto* dtext = new QWidget(dead);
        auto* dv = column(dtext, 0, 2);
        dv->addWidget(label("Dead pixels", "healthDeadTitle", "key", dtext));
        auto* line = label("Stuck sensor pixels", "healthDeadLine", "note", dtext);
        line->setWordWrap(true);
        dv->addWidget(line);
        dh->insertWidget(0, health_icon(QStringLiteral("dead"), dead), 0, Qt::AlignVCenter);   // 1.5 final, second audit
        dh->addWidget(dtext, 1);
        auto* go = new QPushButton("Find", dead);
        go->setProperty("role", "row-link");
        go->setCursor(Qt::PointingHandCursor);
        go->setObjectName("healthDead");
        go->setToolTip("Find the camera sensor's hot, stuck and dead pixels (the same place in every frame) and fix them "
                       "from their neighbours, in every frame and every render; the source file is not changed");
        connect(go, &QPushButton::clicked, this, [this] { open_dead_pixels(); });
        dh->addWidget(go, 0, Qt::AlignVCenter);
        auto* rule = new QFrame(hcard.first);   // the rows apart, as Settings has them
        rule->setObjectName("healthRule");
        rule->setFixedHeight(1);
        hcard.second->addWidget(rule);
        hcard.second->addWidget(dead);
        anv->addWidget(hcard.first);
    }
    // 1.5 final (second design audit, 5 Dec 2026): Highlights, the three switches that decide what happens above white,
    // in one card: Clean skies (Step 15), Keep super-whites (limited-range video's detail over white), and the AI fill.
    anv->addWidget(label("Highlights", "recHighlightsTitle", "title", rec));
    {
        auto hl = card(rec, 12, 10);
        hl.first->setObjectName("recHighlightsCard");
        hl_clean_skies_ = new CheckRow("hlCleanSkies", "Clean skies", "hlCleanSkiesHint", "off", hl.first);
        hl_clean_skies_->setToolTip("Smooths the banding an 8-bit sky shows once its range is opened up; edges and texture stay");
        hl_clean_skies_->clicked = [this] { run("clean-skies"); };
        hl.second->addWidget(hl_clean_skies_);
        hl_super_whites_ = new CheckRow("hlSuperWhites", "Keep super-whites", "hlSuperWhitesHint", "off", hl.first);
        hl_super_whites_->setToolTip("Limited-range video can carry detail above white: keep it as it is, instead of rebuilding "
                                     "it (the controls that rebuild it are off while this is on)");
        hl_super_whites_->clicked = [this] { run("keep-super-whites"); };
        hl.second->addWidget(hl_super_whites_);
        hl_ai_fill_ = new CheckRow("hlAiFill", "AI fill", "hlAiFillHint", "off", hl.first);
        hl_ai_fill_->setToolTip("Draws what the SDR clipped away (a sky, a lamp, a window) with the AI model; Reconstruct's "
                                "AI generation card has its settings and the preview");
        hl_ai_fill_->clicked = [this] { set_deliver("ai_generation", ai_generation_ ? "0" : "1"); };
        hl.second->addWidget(hl_ai_fill_);
        anv->addWidget(hl.first);
    }
    // 1.5 (5 Dec 2026): Reflection on glass, in a window drawn on the picture (app/reflection_panel.cpp).
    anv->addWidget(label("Reflection (Experimental)", "recReflectionTitle", "title", rec));   // 6 Dec: missed its gate (Step 24)
    {
        auto rc = card(rec, 12, 8);
        rc.first->setObjectName("recReflectionCard");
        build_reflection_card(rc.first, rc.second);
        anv->addWidget(rc.first);
    }
    anv->addWidget(label("Reconstruction", "recReconTitle", "title", rec));
    // Not a structured binding: the lambdas below use both, and Apple clang 15
    // cannot capture a structured binding (C++20 allows it, from clang 16).
    auto rcard_rcv = card(rec, 12, 14);
    auto* rcard = rcard_rcv.first;
    auto* rcv = rcard_rcv.second;
    mode_seg_ = new Seg("mode", {{"all", "All"}, {"highlights", "Highlights"}, {"shadows", "Shadows"}, {"off", "Off"}},
                        rcard);
    mode_seg_->clicked = [this](const QString& k) { session_.set_mode(k.toStdString()); };
    rcv->addWidget(mode_seg_);
    auto slider = [&](const QString& lab, const QString& val_id, const QString& unit, const QString& id, int lo,
                      int hi, QLabel*& val_out, QSlider*& out) {
        auto* w = new QWidget(rcard);
        w->setProperty("role", "slider");
        auto* sv2 = column(w, 0, 6);
        auto* top = new QWidget(w);
        auto* tph = new QHBoxLayout(top);
        tph->setContentsMargins(0, 0, 0, 0);
        tph->setSpacing(4);
        tph->addWidget(label(lab, {}, "slider-lab"));
        tph->addStretch(1);
        val_out = label("", val_id, "slider-val");
        tph->addWidget(val_out);
        tph->addWidget(label(unit, {}, "unit"));
        sv2->addWidget(top);
        out = new QSlider(Qt::Horizontal, w);
        out->setObjectName(id);
        out->setRange(lo, hi);
        // 1.5 final (4 Dec 2026, Ahmed: "the reconstruction sliders are half, not full" on Windows): the track always
        // takes the card's whole width, whatever the style's own idea of a slider's size.
        out->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        out->setMinimumWidth(120);
        w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        sv2->addWidget(out, 0);
        rcv->addWidget(w);
    };
    // The page's range inputs, in their own steps: strength 0 to 2 by 0.05,
    // peak -1 to 5 by 0.5. A step n reads back as n / 20 (n / 2): the double
    // the page's parseFloat of the same value gives.
    // 13 Oct 2026: the master exposure, -3 to +3 stops by 0.05 (n / 20), live
    // like strength: one undo entry per drag, double-click resets.
    slider("Exposure", "exposureVal", "EV", "exposure", -60, 60, exposure_val_, exposure_);
    connect(exposure_, &QSlider::sliderPressed, this, [this] { session_.exposure_press(); });
    connect(exposure_, &QSlider::valueChanged, this, [this](int n) {
        if (std::lround(session_.grade.exposure_ev * 20.0) == n) return;   // sync_ui, not a move
        if (!exposure_->isSliderDown()) session_.exposure_press();          // a key or a click on the track
        session_.exposure_input(n / 20.0);
    });
    exposure_->installEventFilter(this);   // double-click: back to 0 (MainWindow::eventFilter)
    slider("Residual strength", "strengthVal", "\u00d7", "strength", 0, 40, strength_val_, strength_);
    // 9 Nov 2026: the clip fill's near-clip detail gain, 1 (off) to 3 by 0.05 (n / 20): the
    // structure an SDR's shoulder flattened (a sky, a window, an open door), amplified. Analytic
    // route only; the learned route's trims are its own.
    slider("Highlight detail", "highlightDetailVal", "\u00d7", "highlightDetail", 20, 60, highlight_detail_val_, highlight_detail_);
    highlight_detail_->setToolTip("The structure that survives just under white (a sky, a window, an open door), amplified; "
                                  "1.00 leaves it as the source has it. Part of the clipped-highlight fill: off with it.");
    connect(highlight_detail_, &QSlider::sliderPressed, this, [this] { session_.highlight_detail_press(); });
    connect(highlight_detail_, &QSlider::valueChanged, this, [this](int n) {
        if (std::lround(session_.grade.highlight_detail * 20.0) == n) return;   // sync_ui, not a move
        if (!highlight_detail_->isSliderDown()) session_.highlight_detail_press();
        session_.highlight_detail_input(n / 20.0);
    });
    slider("Display peak", "peakVal", "nits", "peak", -2, 10, peak_val_, peak_);
    connect(strength_, &QSlider::sliderPressed, this, [this] { session_.strength_press(); });
    connect(strength_, &QSlider::valueChanged, this, [this](int n) {
        if (std::lround(session_.grade.strength * 20.0) == n) return;   // sync_ui, not a move
        if (!strength_->isSliderDown()) session_.strength_press();      // a key or a click on the track
        session_.strength_input(n / 20.0);
    });
    connect(peak_, &QSlider::valueChanged, this, [this](int n) {
        if (std::lround(session_.peak_ev * 2.0) == n) return;
        session_.peak_input(n / 2.0);
    });
    preserve_ = new CheckRow("preserve", "Preserve outside masks", "preserveHint", "do-no-harm", rcard);
    preserve_->clicked = [this] { session_.toggle_preserve(); };
    rcv->addWidget(preserve_);
    // Spec revision 2 (RUDRA 1.1, 5 Nov 2026): limit the reconstruction to a
    // luminance region of the SDR. Off is revision 1 bit for bit; on, every
    // pixel outside the region keeps the baseline exactly.
    region_on_ = new CheckRow("regionOn", "Luminance Range", "regionHint", "off", rcard);
    region_on_->clicked = [this] { session_.set_region_enabled(!session_.grade.region.enabled); };
    rcv->addWidget(region_on_);
    region_box_ = new QWidget(rcard);
    region_box_->setObjectName("regionBox");
    auto* rbv = column(region_box_, 0, 8);
    region_kind_ = new Seg("regionKind", {{"tones", "Highlights + shadows"}, {"band", "Band"}}, region_box_);
    region_kind_->clicked = [this](const QString& k) {
        ReconstructionRegion r = session_.grade.region;
        const bool band = k == "band";
        if (r.band == band) return;
        session_.region_press();
        r.band = band;
        session_.region_input(r);
    };
    rbv->addWidget(region_kind_);
    {   // 1.5 (29 Nov 2026): set the region with one click on the picture (MainWindow::arm_region_pick)
        auto* pick = new QPushButton(QStringLiteral("Pick from the picture"), region_box_);
        pick->setObjectName("regionPick");
        pick->setToolTip(QStringLiteral("Click the brightest area to keep (a lamp, a window, a sky): the highlights start just "
                                        "under its level (in Band, a band around it). AI fill follows the region too"));
        connect(pick, &QPushButton::clicked, this, [this] { arm_region_pick(!region_pick_armed_); });
        rbv->addWidget(pick);
    }
    // RUDRA 1.1: where the region acts, on the frame on screen: a histogram and the viewer tint.
    region_hist_ = new RegionHistogramView(region_box_);
    region_hist_->begin_range = [this] { session_.region_press(); };
    region_hist_->change_edge = [this](bool lower, int code) {
        auto r=session_.grade.region;
        if (!r.enabled) return;
        const float level=code/100.f;
        if (r.band) {
            if (lower) r.band_low=std::min(level,std::max(0.f,r.band_high-.01f));
            else r.band_high=std::max(level,std::min(1.f,r.band_low+.01f));
        } else if (lower) r.shadow_below=level;
        else r.highlight_from=level;
        if (!(r==session_.grade.region)) session_.region_input(r);
    };
    rbv->addWidget(region_hist_);
    region_show_ = new CheckRow("regionShow", "Show on the viewer", "regionShowHint", "tinted", region_box_);
    region_show_->clicked = [this] {
        session_.show_region = !session_.show_region;
        refresh_view_region();
    };
    rbv->addWidget(region_show_);
    auto region_slider = [&](const QString& lab, const QString& id, float ReconstructionRegion::*field, int hi,
                             double scale, int kind, const QString& tip) {
        RegionSlider rs;
        rs.row = new QWidget(region_box_);
        rs.row->setProperty("role", "slider");
        auto* col = column(rs.row, 0, 6);
        auto* top = new QWidget(rs.row);
        auto* th = new QHBoxLayout(top);
        th->setContentsMargins(0, 0, 0, 0);
        th->setSpacing(4);
        th->addWidget(label(lab, {}, "slider-lab"));
        th->addStretch(1);
        rs.value = label("", id + "Val", "slider-val");
        th->addWidget(rs.value);
        col->addWidget(top);
        rs.slider = new QSlider(Qt::Horizontal, rs.row);
        rs.slider->setObjectName(id);
        rs.slider->setToolTip(tip);
        rs.slider->setRange(0, hi);
        col->addWidget(rs.slider);
        rs.field = field;
        rs.scale = scale;
        rs.kind = kind;
        rbv->addWidget(rs.row);
        QSlider* s = rs.slider;
        connect(s, &QSlider::sliderPressed, this, [this] { session_.region_press(); });
        connect(s, &QSlider::valueChanged, this, [this, s, field, scale](int n) {
            ReconstructionRegion r = session_.grade.region;
            if (std::lround(double(r.*field) * scale) == n) return;   // sync_ui, not a move
            if (!s->isSliderDown()) session_.region_press();
            if (field==&ReconstructionRegion::band_low || field==&ReconstructionRegion::band_high) {
                region_hist_->change_edge(field==&ReconstructionRegion::band_low,n);
                const QSignalBlocker guard(s);
                s->setValue(int(std::lround((session_.grade.region.*field)*scale)));
                return;
            }
            r.*field = float(n / scale);
            session_.region_input(r);
        });
        region_sliders_.push_back(rs);
    };
    // Luma and softness in hundredths, strength in twentieths (as Residual strength).
    region_slider("Highlights from", "regionHighFrom", &ReconstructionRegion::highlight_from, 100, 100.0, 1,
                  "SDR luma at the midpoint of the highlight fade");
    region_slider("Highlight softness", "regionHighSoft", &ReconstructionRegion::highlight_softness, 50, 100.0, 1,
                  "Width of the fade centred on the highlight threshold. Zero makes a hard edge.");
    region_slider("Highlight strength", "regionHighStrength", &ReconstructionRegion::highlight_strength, 40, 20.0, 0,
                  "How much of the reconstruction the highlights receive");
    region_slider("Shadows below", "regionShadowBelow", &ReconstructionRegion::shadow_below, 100, 100.0, 1,
                  "SDR luma at the midpoint of the shadow fade");
    region_slider("Shadow softness", "regionShadowSoft", &ReconstructionRegion::shadow_softness, 50, 100.0, 1,
                  "Width of the fade centred on the shadow threshold. Zero makes a hard edge.");
    region_slider("Shadow strength", "regionShadowStrength", &ReconstructionRegion::shadow_strength, 40, 20.0, 0,
                  "How much of the reconstruction the shadows receive");
    region_slider("Band low", "regionBandLow", &ReconstructionRegion::band_low, 100, 100.0, 2,
                  "The bottom of the SDR band the reconstruction is limited to");
    region_slider("Band high", "regionBandHigh", &ReconstructionRegion::band_high, 100, 100.0, 2,
                  "The top of the SDR band the reconstruction is limited to");
    region_slider("Band softness", "regionBandSoft", &ReconstructionRegion::band_softness, 50, 100.0, 2,
                  "Width of each fade, centred on the lower and upper thresholds.");
    rcv->addWidget(region_box_);
    // 1.2.6 (user feedback: a cleaner UI, no function lost): Mode, Exposure, Display peak and the
    // region in sight (and Residual strength, Simple's Strength); Highlight detail and Preserve
    // outside masks one click away.
    add_fold(rcv, rcard, QStringLiteral("recMore"), QStringLiteral("More"),
             {highlight_detail_->parentWidget(), preserve_}, QStringLiteral("ui/recMoreOpen"),
             true);
    rcard->setObjectName("recReconCard");
    anv->addWidget(rcard);
    {   // Shown on the learned route: these grade the analytic reconstruction only.
        // 6 Nov 2026: the luminance region reaches the learned route too (aces_region_blend), so it is
        // left out of this note and stays enabled (colorist_tab.cpp locks the rest).
        auto* rn = label("Analytic controls inactive", "routeNoteRec", "small", rec);
        rn->setToolTip(tr("Use the ACES trims above. Luminance Range works on both routes."));
        rn->setWordWrap(true);
        rn->hide();
        anv->addWidget(rn);
    }
    auto* n1 = label("The reconstruction is applied where clipping or crushed shadows made the SDR mapping "
                     "non-invertible. Everywhere else the analytic baseline is preserved unchanged.",
                     {}, "note-p", rec);
    n1->setWordWrap(true);
    notes_.push_back(n1);
    anv->addWidget(n1);
    // 1.5 final (6 Dec 2026, Ahmed: organise the full panel): the inspector in the order the work goes. What the file
    // is (Source), what is wrong with it (Picture health), the reconstruction itself, then what happens above white
    // (Highlights) and on glass (Reflection); the settings few shots need fold at the end: Calibration (the anchors and
    // the graded reference, out of Source's Details, where they had nothing to do with the curve) and Region exposure.
    {
        QWidget* after = n1;
        for (const char* id : {"recHighlightsTitle", "recHighlightsCard", "recReflectionTitle", "recReflectionCard"}) {
            auto* w = analytic->findChild<QWidget*>(QLatin1String(id), Qt::FindDirectChildrenOnly);
            if (!w) w = findChild<QWidget*>(QLatin1String(id));
            if (!w || anv->indexOf(w) < 0) continue;
            anv->removeWidget(w);
            anv->insertWidget(anv->indexOf(after) + 1, w);
            after = w;
        }
        auto ccard = card(rec, 12, 12);
        ccard.first->setObjectName("recCalibrationCard");
        for (const char* id : {"calibrate", "reference"}) {
            auto* w = source_panel_->findChild<QWidget*>(QLatin1String(id));
            if (!w) continue;
            if (QWidget* old = w->parentWidget(); old && old->layout()) old->layout()->removeWidget(w);
            w->setParent(ccard.first);
            ccard.second->addWidget(w);
            if (auto* l = w->layout(); l && QLatin1String(id) == QLatin1String("calibrate")) {
                QMargins m = l->contentsMargins();
                m.setTop(0);   // the card's own padding is the top
                l->setContentsMargins(m);
            }
            w->show();
        }
        anv->addWidget(ccard.first);
        add_fold(anv, analytic, QStringLiteral("recCalibration"), QStringLiteral("Calibration"), {ccard.first},
                 QStringLiteral("ui/recCalibrationOpen"), true);
    }
    recv->addWidget(analytic);
    // AI generation (21 Nov 2026, user feedback): the AI fill's own place. Its switch turns it on for the
    // shot; then the area it regenerates (v3 clipped pixels or the v4.3 region, the thresholds, "Where it
    // fills"), the prompt, Preview and every setting are here. The viewer's "AI fill" button shows the fill
    // or the master in one click, and Deliver's one checkbox says whether the export includes it.
    // The controls keep their deliverAi* names (settings keys, the batch and the tests read them).
    {
        auto ai_card = card(rec, 12, 4);
        QWidget* kc = ai_card.first;
        auto* kcv = ai_card.second;
        kc->setObjectName("reconAiCard");
        auto* gen = new CheckRow("reconAiGeneration", "AI generation", "reconAiGenerationHint", "experimental", kc);
        gen->setToolTip("Turns the AI fill on for this shot: choose what it regenerates, preview it on the frame at "
                        "the playhead and set it up here. The viewer's AI fill button then shows the fill or the "
                        "master; Deliver \u203a AI Fill Generation (Experimental) puts it in the export");
        gen->clicked = [this] { set_deliver("ai_generation", ai_generation_ ? "0" : "1"); };
        kcv->addWidget(gen);
        {
            auto* box = new QWidget(kc);
            box->setObjectName("deliverAiFillOptions");
            auto* bv = column(box, 0, 2);
            bv->setContentsMargins(14, 0, 0, 4);
            {
                auto* kd = new CheckRow("deliverAiKeepDetail", "Keep small and thin bright parts", "deliverAiKeepDetailHint",
                                        "region: gratings, railings, lamps stay the master", box);
                kd->setToolTip("The region fill only (v5, v4.3). Bright parts that are thin or broken up (a floor grating, a railing) or "
                               "smaller than 0.05 % of the frame (a practical lamp, a glint) keep the master instead of "
                               "being redrawn. Off is the region fill as its checks ran. \"Where it fills\" follows it.");
                kd->clicked = [this] { set_deliver("ai_keep_detail", deliver_.ai.rerender_keep_detail ? "0" : "1"); };
                bv->addWidget(kd);
                // 1.5: one file with the fill, the picture before it and the masks (ACEScg; off by default)
                auto* km = new CheckRow("deliverAiKeepMaster", "Keep the unfilled picture as a layer", "deliverAiKeepMasterHint",
                                        "master.R/G/B in each filled EXR", box);
                km->clicked = [this] { set_deliver("ai_keep_master", deliver_.ai.keep_master_layer ? "0" : "1"); };
                bv->addWidget(km);
            }
            {   // 6 Nov 2026: the suggested prompts first, one click each (Suggest fills them in)
                auto* chips = new QWidget(box);
                chips->setObjectName("aiSuggestChips");
                auto* cv = new QVBoxLayout(chips);
                cv->setContentsMargins(0, 0, 0, 2);
                cv->setSpacing(2);
                bv->addWidget(chips);
            }
            auto spin = [&](const char* id, const QString& key, int lo, int hi, const QString& special, const char* tip) {
                auto* sb = new QSpinBox(box);
                sb->setObjectName(id);
                sb->setRange(lo, hi);
                if (!special.isEmpty()) sb->setSpecialValueText(special);
                connect(sb, &QSpinBox::valueChanged, this, [this, key](int value) { set_deliver(key, QString::number(value)); });
                auto* r = new QWidget(box);
                auto* rcol = column(r, 0, 2);
                rcol->addWidget(label(QString::fromUtf8(tip).section('|', 0, 0), {}, "note", r));
                sb->setToolTip(QString::fromUtf8(tip).section('|', 1));
                sb->setParent(r);
                rcol->addWidget(sb);
                bv->addWidget(r);
            };
            auto line = [&](const char* id, const QString& key, const QString& head, const QString& placeholder) {
                auto* le = new PromptEdit(box, 4);   // 1.5 final: the whole prompt in sight, four lines, wrapped
                le->setObjectName(id);
                le->setPlaceholderText(placeholder);
                le->setToolTip(QStringLiteral("Ctrl+Enter or a click elsewhere keeps it"));
                le->finished = [this, le, key] { set_deliver(key, le->text()); };
                bv->addWidget(label(head, QString::fromLatin1(id) + QStringLiteral("Label"), "note", box));
                bv->addWidget(le);
            };
            line("deliverAiPromptHighlight", "ai_prompt_highlight", "Prompt", "what is in the bright area (optional)");
            line("deliverAiPromptShadow", "ai_prompt_shadow", "Shadow prompt", "what is in the dark area (optional)");
            {   // RUDRA 1.1: suggest a prompt from the frame's clipped areas, or pick a preset
                auto* sg = new QPushButton("Suggest a prompt\u2026", box);
                sg->setObjectName("deliverAiSuggest");
                sg->setToolTip("Suggests a prompt for this shot: a small captioning model (Florence-2, about 0.5 GB, "
                               "downloaded once) describes the frame and its bright area, and \"From this shot\" says "
                               "what is there (a hazy sky through a door, a lamp, a window). The presets follow, picked "
                               "from the clipped areas' size, place, shape and colour. A preset marked ready needs no "
                               "text model when the fill starts");
                connect(sg, &QPushButton::clicked, this, [this] { suggest_genfill_prompt(); });
                bv->addWidget(sg);
            }
            // 12 Nov 2026: the thresholds and the tuning controls fold away behind "Advanced" (the card was
            // a wall of fields, taller than the panel). Whether it is open is remembered.
            QWidget* const ai_box = box;
            QVBoxLayout* const ai_bv = bv;
            {
                auto* fold = new QPushButton(box);
                fold->setObjectName("deliverAiAdvanced");
                fold->setCheckable(true);
                fold->setFixedHeight(26);
                // 1.5 row 60: what the fold holds for the region fill (v5); v3's thresholds, brightness, strengths, detail
                // and flicker fallback are hidden since v3 was retired.
                fold->setToolTip("Seed and steps. The region fill sets the rest itself");
                auto* adv = new QWidget(box);
                adv->setObjectName("deliverAiAdvancedBox");
                auto* av = column(adv, 0, 2);
                const bool open = QSettings().value("deliver/aiAdvancedOpen", false).toBool();
                fold->setChecked(open);
                fold->setText(open ? QStringLiteral("Advanced \u25BE") : QStringLiteral("Advanced \u25B8"));
                adv->setVisible(open);
                connect(fold, &QPushButton::toggled, this, [fold, adv](bool on) {
                    adv->setVisible(on);
                    fold->setText(on ? QStringLiteral("Advanced \u25BE") : QStringLiteral("Advanced \u25B8"));
                    QSettings().setValue("deliver/aiAdvancedOpen", on);
                });
                bv->addWidget(fold);
                bv->addWidget(adv);
                box = adv;
                bv = av;
            }
            spin("deliverAiTauHigh", "ai_tau_high", 128, 256, {},
                 "Highlight threshold (8-bit code)|The model sees codes at or above it; it fills only the fully "
                 "clipped areas among them (code 255). 256 fills no highlights. \"Where it fills\" shows both");
            spin("deliverAiTauLow", "ai_tau_low", -1, 64, "off",
                 "Shadow threshold (8-bit code)|Codes at or below it are filled; off fills no shadows");
            spin("deliverAiSeed", "ai_seed", 0, 999999, {}, "Seed|Another seed gives another plausible fill");
            spin("deliverAiSteps", "ai_steps", 1, 100, {}, "Steps|Denoising steps: more is slower, often cleaner (20)");
            {   // v3 (30 Oct 2026): the AI draws the shape; how bright it is comes from RUDRA's estimate plus this
                auto* r = new QWidget(box);
                auto* rcol = column(r, 0, 2);
                rcol->addWidget(label("Highlight brightness (stops)", {}, "note", r));
                auto* bs = new QDoubleSpinBox(r);
                bs->setObjectName("deliverAiBrightness");
                bs->setRange(-3.0, 3.0);
                bs->setSingleStep(0.25);
                bs->setDecimals(2);
                bs->setSuffix(" stops");
                bs->setToolTip("How much brighter (or darker) than RUDRA's estimate the filled highlights are. "
                               "0 = the estimate. The AI draws the shape inside a clipped area; its brightness is yours to set");
                connect(bs, &QDoubleSpinBox::valueChanged, this, [this](double v) { set_deliver("ai_brightness", QString::number(v, 'g', 6)); });
                rcol->addWidget(bs);
                bv->addWidget(r);
            }
            // RUDRA 1.1 (5 Nov 2026): prompt strength and detail strength, 0 to 2, 1 = AI fill v3 as gated.
            auto dspin = [&](const char* id, const QString& key, const QString& head, const QString& tip) {
                auto* r = new QWidget(box);
                auto* rcol = column(r, 0, 2);
                rcol->addWidget(label(head, {}, "note", r));
                auto* ds = new QDoubleSpinBox(r);
                ds->setObjectName(id);
                ds->setRange(0.0, 2.0);
                ds->setSingleStep(0.1);
                ds->setDecimals(2);
                ds->setValue(1.0);
                ds->setToolTip(tip);
                connect(ds, &QDoubleSpinBox::valueChanged, this, [this, key](double v) { set_deliver(key, QString::number(v, 'g', 6)); });
                rcol->addWidget(ds);
                bv->addWidget(r);
            };
            dspin("deliverAiPromptStrength", "ai_prompt_strength", "Prompt strength",
                  "How strongly the highlight and shadow prompts steer their regions. 1 is the "
                  "default; 0 ignores the prompts; above 1 is experimental. No effect without a prompt");
            dspin("deliverAiShapeGain", "ai_shape_gain", "Detail strength",
                  "How much the drawn shape varies the brightness inside a filled area. 1 = as tested; "
                  "0 = a flat fill at the estimated brightness");
            {   // 7 Nov 2026: the model's pixels spent on the clipped area, not the whole frame
                auto* fo = new CheckRow("deliverAiFocus", "More detail in the filled area", "deliverAiFocusHint",
                                        "draws only around it", box);
                fo->setToolTip("The fill model works at about 832 x 480. On, it sees only boxes around the shot's "
                               "clipped areas (one per group of areas, the same for every frame), each drawn at up "
                               "to that size: a lamp or a window in a 4K frame at full resolution, a sky in a door "
                               "at about twice the detail. Each box is one more model run, so it takes longer. "
                               "Small specks far from the main areas keep the master. Off = the whole frame at the "
                               "model's size");
                fo->clicked = [this] { set_deliver("ai_focus", deliver_.ai.focus_region ? "0" : "1"); };
                bv->addWidget(fo);
            }
            {   // RUDRA 1.1 priority 5: the fallback when the fill flickers
                auto* fb = new CheckRow("deliverAiFallback", "Drop flickering fill", "deliverAiFallbackHint",
                                        "keep the master there", box);
                fb->setToolTip("A fill region (a lamp, an arc, a window) whose fill jumps by more than a quarter stop "
                               "into a frame AND out of it (a one-frame flicker) is written as the master's own pixels "
                               "in that frame; the frame's other regions keep their fill (1.3.1; before, the whole "
                               "frame was dropped). A fill that starts or ends is kept. Every dropped region is counted "
                               "in genfill.json (regions_fell_back) and the QC report");
                fb->clicked = [this] { set_deliver("ai_fallback", deliver_.ai.fallback ? "0" : "1"); };
                bv->addWidget(fb);
            }
            box = ai_box;   // the fold ends: what follows is always shown
            bv = ai_bv;
            {
                auto* rn = label("Fills only inside the luminance region set on the Reconstruct card.",
                                 "deliverAiRegion", "small", box);
                rn->setWordWrap(true);
                rn->hide();
                bv->addWidget(rn);
            }
            auto* setup = label("", "deliverAiSetup", "small", box);
            setup->setWordWrap(true);
            bv->addWidget(setup);
            {   // Where the model is, and the last fill's review before it goes to a client (28 Oct 2026 review).
                auto* row = new QWidget(box);
                auto* rh = new QHBoxLayout(row);
                rh->setContentsMargins(0, 4, 0, 0);
                auto* su = new QPushButton("Setup…", row);
                su->setObjectName("deliverAiSetupButton");
                su->setToolTip("Where the Python, the repository, Wan2.1-VACE and the RUDRA LoRA are; checks them");
                connect(su, &QPushButton::clicked, this, [this] { GenFillSetupDialog(this).exec(); sync_deliver(); });
                auto* review = new QPushButton("Review fill…", row);
                review->setObjectName("deliverAiReview");
                review->setToolTip("Page through the last AI fill (or one you pick): A master, B fill, the invented pixels, "
                               "and the frames where the fill flickers");
                connect(review, &QPushButton::clicked, this, [this] { review_genfill(); });
                rh->addWidget(su);
                rh->addWidget(review);
                rh->addStretch(1);
                bv->addWidget(row);
            }
            {   // 1.2.6 (18 Nov 2026, user feedback on 09V.mp4): on this frame, how much the fill changes and
                // how much its model only sees, and the viewer's picture of both (MainWindow::sync_ai_frame_info).
                auto* info = label("", "deliverAiFrameInfo", "small", box);
                info->setWordWrap(true);
                info->hide();
                bv->addWidget(info);
                auto* row = new QWidget(box);
                auto* rh = new QHBoxLayout(row);
                rh->setContentsMargins(0, 2, 0, 0);
                auto* where = new QPushButton("Where it fills", row);
                where->setObjectName("deliverAiShowRegion");
                where->setCheckable(true);
                where->setToolTip("Solid orange shows the area to fill. Tinted areas keep the original picture. Click again to return.");
                connect(where, &QPushButton::toggled, this, [this](bool on) { set_ai_region_view(on); });
                rh->addWidget(where);
                rh->addStretch(1);
                bv->addWidget(row);
            }
            {   // Before the whole shot (4 Nov 2026): the frames around the playhead, filled and shown in the viewer.
                auto* row = new QWidget(box);
                auto* rh = new QHBoxLayout(row);
                rh->setContentsMargins(0, 4, 0, 0);
                auto* pv = new QPushButton("Preview AI fill", row);
                pv->setObjectName("deliverAiPreview");
                pv->setToolTip("Fills the frame at the playhead with these settings and shows it in the viewer (its AI "
                               "fill button then switches between the fill and the master); with Deliver's AI Fill "
                               "Generation ticked, the render fills the whole shot. The fill model stays loaded, so the "
                               "next preview is quicker");
                connect(pv, &QPushButton::clicked, this, [this] { preview_genfill(); });
                rh->addWidget(pv, 1);
                bv->addWidget(row);
                // 21 Nov 2026 (user feedback): fill or master is the viewer's one AI fill button; the card keeps
                // only what the viewer has no button for, the pixels the preview invented.
                row = new QWidget(box);
                rh = new QHBoxLayout(row);
                rh->setContentsMargins(0, 2, 0, 0);
                rh->setSpacing(4);
                auto* inv = new QPushButton(QStringLiteral("Show what it invented"), row);
                inv->setObjectName("deliverAiShowMask");
                inv->setCheckable(true);
                inv->setToolTip("White where the AI fill invented the pixels on the previewed frame. Click again, or "
                                "the viewer's AI fill button, for the picture");
                connect(inv, &QPushButton::clicked, this, [this](bool on) { show_genfill_preview(on ? "mask" : "fill"); });
                rh->addWidget(inv, 1);
                bv->addWidget(row);
                // 1.2.7's note on what a finished preview changed in the view and why (frame_genfill_preview);
                // was over the viewer, in the prompt bar that is gone.
                auto* vh = label("", "deliverAiViewHint", "small", box);
                vh->setWordWrap(true);
                vh->hide();
                bv->addWidget(vh);
                auto* ps = label("", "deliverAiPreviewStatus", "small", box);
                ps->setWordWrap(true);
                bv->addWidget(ps);
                // 1.2.6 (user request): how far the AI fill is, preview or render (MainWindow::set_ai_progress)
                auto* bar = new QProgressBar(box);
                bar->setObjectName("deliverAiProgress");
                bar->setRange(0, 1000);
                bar->setTextVisible(true);
                bar->setFixedHeight(16);
                bar->hide();
                bv->addWidget(bar);
            }
            {   // 1.2.6 (user feedback: the card read as a wall): first whether the fill is set up
                // (and Setup…), then the prompt, then Preview; the tuning folds away last.
                auto* status = box->findChild<QWidget*>("deliverAiSetup");
                auto* setup_row = box->findChild<QWidget*>("deliverAiSetupButton");
                setup_row = setup_row ? setup_row->parentWidget() : nullptr;
                int at = 0;
                for (QWidget* w : {status, setup_row})
                    if (w) {
                        bv->removeWidget(w);
                        bv->insertWidget(at++, w);
                    }
                for (const char* id : {"deliverAiAdvanced", "deliverAiAdvancedBox"})
                    if (auto* w = box->findChild<QWidget*>(id)) {
                        bv->removeWidget(w);
                        bv->addWidget(w);
                    }
                // 1.2.6: one prompt in sight; the shadow prompt is the first of the Advanced settings
                if (auto* adv = box->findChild<QWidget*>("deliverAiAdvancedBox")) {
                    auto* av = static_cast<QVBoxLayout*>(adv->layout());
                    int k = 0;
                    for (const char* id : {"deliverAiPromptShadowLabel", "deliverAiPromptShadow"})
                        if (auto* w = box->findChild<QWidget*>(id)) {
                            bv->removeWidget(w);
                            w->setParent(adv);
                            av->insertWidget(k++, w);
                        }
                }
            }
            kcv->addWidget(box);
        }
        recv->addWidget(kc);
        // The card's prompt suggestions get their first state once the window is built.
        QTimer::singleShot(0, this, [this] { refresh_prompt_chips(); });
    }
    pages->addWidget(rec);
    pages_.push_back(rec);

    // Grade. 1.2.6 (18 Nov 2026, user feedback: "what is the Grade tab, is it useful?"): its one
    // tool, Region EV, grades the analytic route only, so the tab is gone and Region EV is a fold at
    // the end of Reconstruct's analytic controls, shown on the analytic route (colorist_tab.cpp).
    // The page stays, empty, so the pages keep their places; show_tab("grade") opens the fold.
    auto* grade = new QWidget;
    auto* gv = anv;
    QWidget* const gparent = analytic;
    auto [gcard, gcv] = card(gparent, 4, 0);
    gcv->addWidget(panel_label("Region EV", "3", "regionCount", gcard));
    region_count_ = gcard->findChild<QLabel*>("regionCount");
    regions_ = new RegionEditor(session_, gcard);
    regions_->mask_pressed = [this](int band) { arm_mask(session_.painted_band() == band ? -1 : band); };
    gcv->addWidget(regions_);
    mask_panel_ = new MaskPanel(session_, gcard);
    mask_panel_->done = [this] { arm_mask(-1); };
    gcv->addWidget(mask_panel_);
    gv->addWidget(gcard);
    {
        auto* rn = label("Learned ACES 2.0 is rendering: region exposure is the analytic master's and does not reach "
                         "the learned frames or renders.", "routeNoteGrade", "small", gparent);
        rn->setWordWrap(true);
        rn->hide();
        gv->addWidget(rn);
    }
    auto* n2 = label("A region is a soft luminance qualifier, not a mask, so it follows the picture. Drag a value to "
                     "scrub it, double-click to zero it. Master applies the identical qualifier and gain to the file.",
                     {}, "note-p", gparent);
    n2->setWordWrap(true);
    notes_.push_back(n2);
    gv->addWidget(n2);
    add_fold(anv, analytic, QStringLiteral("recRegionEv"), QStringLiteral("Region exposure"),
             {gcard, gparent->findChild<QLabel*>("routeNoteGrade"), n2}, QStringLiteral("ui/recRegionEvOpen"), true);
    for (const QString& id : {QStringLiteral("recCalibration"),QStringLiteral("recRegionEv")}) {
        auto* button=analytic->findChild<QPushButton*>(id);
        auto* box=analytic->findChild<QWidget*>(id+"Box");
        if (!button || !box) continue;
        auto* group=styled(id+"Group");
        auto* content=column(group,0,12);
        anv->insertWidget(anv->indexOf(button),group);
        content->addWidget(button);
        content->addWidget(box);
    }
    pages->addWidget(grade);
    pages_.push_back(grade);

    // Deliver
    auto* del = ctl();
    auto* dv = column(del, 0, 12);
    dv->addWidget(label("Delivery", "deliveryHeading", "title", del));
    auto* stages = new Seg("studioDelivery", {{"format","Format"},{"options","Options"},{"destination","Destination"}}, del);
    stages->setFixedHeight(34);
    stages->set_on("format");
    stages->hide();
    stages->clicked = [this,stages](const QString& k) {
        stages->set_on(k);
        sync_preview_inspector();
    };
    dv->addWidget(stages);
    // Simple's Deliver (29 Oct 2026): four choices; Custom… opens the full What to write card.
    {
        auto [pc, pcv] = card(del, 12, 8);
        pc->setObjectName("deliverPresets");
        pcv->addWidget(label("What do you need?", {}, "card-head", pc));
        auto* presets = new Seg("deliverPreset",
                                {{"master", "Grading master\nACES 2065-1 EXR, for the colourist"},
                                 {"hdr10", "HDR10 movie\nHEVC 10-bit, PQ 1000 nits, with metadata"},
                                 {"hlg", "Broadcast HDR\nHLG, ProRes 422 HQ"},
                                 {"custom", "Custom\u2026\nEvery format, colour and codec"}},
                                pc, true, 1);
        presets->clicked = [this](const QString& k) { apply_deliver_preset(k); };
        pcv->addWidget(presets);
        pc->hide();
        dv->addWidget(pc);
    }
    // Full's cards (and Simple's Custom…), under one parent so Simple hides them at once.
    auto* full_cards = new QWidget(del);
    full_cards->setObjectName("deliverFullCards");
    auto* groups = column(full_cards,0,12);
    auto* formats = styled("studioFormats");
    auto* options = styled("studioOptions");
    groups->addWidget(formats);
    groups->addWidget(options);
    auto* fcv_outer = column(formats, 0, 12);
    // 18 Nov 2026 (1.2.6, user feedback: Full's Deliver was one crowded card): five cards,
    // in the order a delivery is decided. Format (what to write), The file (read-only: what
    // that makes), Extras (mattes, brackets), AI fill, the analytic master's options; Render last.
    auto [fcard, fcv] = card(del, 12, 0);
    fcard->setObjectName("deliverSignalCard");
    fcv->addWidget(info_head(QStringLiteral("The file"),
                             QStringLiteral("What the choices above make. Nothing here is set by hand: change "
                                            "Source, Output, Colour or Encoding and these follow."),
                             fcard));
    container_field_ = label("OpenEXR \u2014 ACES 2065-1", "containerField", "value");
    primaries_field_ = label("AP0 (ST 2065-4)", "primariesField", "value");
    for (auto* r : {row("Container", container_field_, "field"),
                    row("Transfer", label("linear (scene-referred)", "transferField", "value"), "field"),
                    row("Primaries", primaries_field_, "field"),
                    row("White", label("diffuse 1.0 = 203 nits", "whiteField", "value"), "field")}) {
        r->layout()->setContentsMargins(0, 7, 0, 7);
        fcv->addWidget(r);
    }
    for (auto* v : {container_field_, primaries_field_}) v->setWordWrap(true);
    if (auto* tf = fcard->findChild<QLabel*>("transferField")) tf->setWordWrap(true);
    if (auto* wf = fcard->findChild<QLabel*>("whiteField")) {
        wf->setWordWrap(true);
        wf->parentWidget()->setObjectName("whiteRow");
    }
    // What renders the files and what they are (27 Oct 2026, deliver_choice.hpp):
    // each control under its name, as the Render card's fields are.
    {
        auto [kc, kcv] = card(del, 12, 4);
        kc->setObjectName("deliverCard");
        kcv->addWidget(label("Format", {}, "card-head", kc));
        auto field = [&](const QString& key, QWidget* control, const char* id, const char* tip) {
            auto* w = new QWidget(kc);
            w->setObjectName(id);
            auto* fv = column(w, 0, 4);
            fv->setContentsMargins(0, 4, 0, 2);
            fv->addWidget(label(key, {}, "note", w));
            control->setParent(w);
            control->setToolTip(QString::fromUtf8(tip));
            // A long popup item must never widen the fixed inspector beyond its viewport.
            if (auto* combo = qobject_cast<QComboBox*>(control))
                combo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            fv->addWidget(control);
            kcv->addWidget(w);
        };
        {   // 1.5 Step 7: one button for the curve, the route, the AI fill and the output, with the reason
            auto* row = new QWidget(kc);
            auto* rh = new QHBoxLayout(row);
            rh->setContentsMargins(0, 2, 0, 2);
            auto* autob = new QPushButton("Auto", row);
            autob->setObjectName("deliverAuto");
            autob->setProperty("role", "primary");
            autob->setToolTip("Choose the source curve, the route, whether the AI fill is needed and a grading-master output "
                              "for this shot, from its tags and its clipped areas; the reason is shown below");
            rh->addWidget(autob);
            rh->addStretch(1);
            kcv->addWidget(row);
            // 1.5 final (Ahmed, 5 Dec: the line was cut off): a NoteLabel, as tall as its text; the short reason, the whole
            // one on hover (run_auto)
            auto* note = new NoteLabel({}, "deliverAutoNote", "note", kc);
            note->setProperty("class", "small");
            note->setWordWrap(true);
            note->hide();
            kcv->addWidget(note);
            connect(autob, &QPushButton::clicked, this, [this] { run_auto(); });
        }
        {   // 1.5 Step 18 (2 Dec 2026): presets per screen (deliver_choice.hpp deliver_presets)
            auto* pr = new QComboBox;
            pr->setObjectName("deliverFor");   // not "deliverPreset": Simple's Deliver segment has that name
            pr->addItem("Custom", "custom");
            for (const DeliverPreset& p : deliver_presets()) {
                pr->addItem(p.label, p.id);
                pr->setItemData(pr->count() - 1, p.tip, Qt::ToolTipRole);
            }
            connect(pr, &QComboBox::activated, this, [this, pr](int i) { apply_deliver_for(pr->itemData(i).toString()); });
            field("For", pr, "deliverForRow",
                  "Every choice below set for where the file is going: an HDR TV, a phone or YouTube, or a colourist's "
                  "grading suite. Custom once a choice is changed by hand");
        }
        auto* src = new Seg("deliverSource", {{"aces", "Learned ACES 2.0"}, {"analytic", "Analytic"}});
        src->clicked = [this](const QString& k) { set_deliver("source", k); };
        field("Source", src, "deliverSourceRow",
              "What renders the files: the learned ACES 2.0 model (what the viewer shows when it is loaded) "
              "or the analytic reconstruction");
        {   // 9 Nov 2026: the learned route chosen for a source whose curve is not ACES (sync_deliver)
            auto* n = new NoteLabel(aces_curve_note(), "deliverCurveNote", "small", kc);
            n->hide();
            kcv->addWidget(n);
            // 1.2.6 (readiness report, checklist item 4): the fix one click away
            auto* use = new QPushButton("Use the analytic route", kc);
            use->setObjectName("deliverUseAnalytic");
            use->setToolTip("Render this shot with the analytic reconstruction, the route for an SDR not made through ACES 2.0");
            use->hide();
            connect(use, &QPushButton::clicked, this, [this] { set_deliver("source", "analytic"); });
            kcv->addWidget(use);
        }
        auto* out = new Seg("deliverOutput", {{"still", "Still"}, {"sequence", "Sequence"}, {"movie", "Movie"}});
        out->clicked = [this](const QString& k) { set_deliver("output", k); };
        field("Output", out, "deliverOutputRow",
              "Still: the frame on screen. Sequence: every loaded frame, one file each. Movie: one MOV, MP4 or MXF file");
        auto* image = new QComboBox;
        image->setObjectName("deliverImage");
        image->addItem("EXR · 32-bit float", "exr32");
        image->addItem("EXR · 16-bit half", "exr16");
        image->addItem("DPX · 10-bit", "dpx10");
        image->addItem("DPX · 12-bit", "dpx12");
        image->addItem("DPX · 16-bit", "dpx16");
        image->addItem("TIFF · 16-bit", "tiff16");
        connect(image, &QComboBox::activated, this, [this, image](int i) { set_deliver("image", image->itemData(i).toString()); });
        field("Format", image, "deliverImageRow", "The file type of a still or a sequence");
        // 12 Nov 2026: short names (four long ones were cut off in the column); the full ones in the tips.
        auto* gamut = new Seg("deliverGamut", {{"ap0", "AP0"}, {"acescg", "ACEScg"}, {"linear", "2020"}, {"rec709", "709"}});   // "Rec.2020" was still cut off
        gamut->clicked = [this](const QString& k) { set_deliver("gamut", k); };
        gamut->button("ap0")->setToolTip("ACES 2065-1 (AP0): the archive and interchange master");
        gamut->button("acescg")->setToolTip("ACEScg (AP1): for compositing");
        gamut->button("linear")->setToolTip("Rec.2020, linear");
        gamut->button("rec709")->setToolTip("Rec.709, linear");
        field("Colour", gamut, "deliverGamutRow",
              "The EXR's primaries: ACES 2065-1 (AP0, the archive and interchange master) or ACEScg (AP1, for compositing)");
        auto* bits = new Seg("deliverBits", {{"10", "10-bit"}, {"12", "12-bit"}, {"16", "16-bit"}});
        bits->button("12")->setToolTip("Experimental 12-bit export. ProRes XQ supports straight alpha. DNxHR carries colour only.");
        bits->clicked = [this](const QString& k) { set_deliver("bits", k); };
        field("Bit depth", bits, "deliverBitsRow",
              "10-bit ProRes, HEVC or DNxHR. 12-bit XQ or DNxHR where available. 16-bit uncompressed RGB QuickTime.");
        auto* codec = new QComboBox;
        codec->setObjectName("deliverCodec");
        codec->addItem("ProRes 422 HQ \u00b7 10-bit 4:2:2", "prores422hq");
        codec->addItem("ProRes 4444 \u00b7 4:4:4 (10-bit input)", "prores4444");
        codec->addItem("ProRes 4444 XQ \u00b7 10-bit 4:4:4", "prores4444xq");
        codec->addItem("HEVC HDR10 \u00b7 Main 10 MP4", "hevc10");
        codec->addItem("DNxHR HQX · 10-bit 4:2:2 MXF OP1a", "dnxhr_hqx");
        codec->addItem("DNxHR 444 · 10-bit 4:4:4 MXF OP1a", "dnxhr_444");
        connect(codec, &QComboBox::activated, this, [this, codec](int i) { set_deliver("codec", codec->itemData(i).toString()); });
        field("Codec", codec, "deliverCodecRow",
              "ProRes writes MOV. DNxHR writes MXF OP1a. HEVC HDR10 writes Main 10 MP4 with measured MaxCLL and MaxFALL.");
        auto* enc = new Seg("deliverEncoding",
                            {{"logc4", "LogC4"}, {"acescct", "ACEScct"}, {"pq", "PQ"}, {"hlg", "HLG"}, {"sdr", "SDR"}});
        // Keep all five encoding labels inside the 320 px inspector, including its scrollbar.
        enc->setStyleSheet(QStringLiteral("QWidget#deliverEncoding QPushButton { padding: 4px 6px; }"));
        enc->clicked = [this](const QString& k) { set_deliver("encoding", k); };
        enc->button("logc4")->setToolTip("ARRI LogC4 in ARRI Wide Gamut 4: the scene-linear master, no peak or knee");
        enc->button("acescct")->setToolTip("ACEScct in ACES AP1: the scene-linear master, no peak or knee");
        field("Encoding", enc, "deliverEncodingRow",
              "How a DPX or a movie holds the master: a camera log (scene-referred), or an ACES 2.0 output "
              "(PQ, HLG, or the SDR Rec.709 trim pass of the same master)");
        auto* pk = new Seg("deliverPqPeak", {{"1000", "1000"}, {"2000", "2000"}, {"4000", "4000"}});
        pk->clicked = [this](const QString& k) { set_deliver("pq_peak", k); };
        field("PQ peak", pk, "deliverPqPeakRow",
              "The ACES 2.0 HDR output's peak, in nits (P3 D65): 1000 for HDR10 and most streaming, 2000 / 4000 "
              "for Dolby Vision mastering and theatrical HDR");
        auto* fps = new QComboBox;
        fps->setObjectName("deliverFps");
        for (const auto& [text, value] : std::initializer_list<std::pair<const char*, double>>{
                 {"23.976", 24000.0 / 1001.0}, {"24", 24.0}, {"25", 25.0}, {"29.97", 30000.0 / 1001.0},
                 {"30", 30.0}, {"48", 48.0}, {"50", 50.0}, {"59.94", 60000.0 / 1001.0}, {"60", 60.0}})
            fps->addItem(text, value);
        fps->setCurrentIndex(1);
        connect(fps, &QComboBox::activated, this,
                [this, fps](int i) { set_deliver("fps", QString::number(fps->itemData(i).toDouble(), 'g', 12)); });
        field("Frame rate", fps, "deliverFpsRow", "A movie made from stills has no clock of its own: its frame rate");
        {   // 1.3 (23 Nov 2026): Output size; sync_deliver adds the size each writes for the shot
            auto* sz = new QComboBox;
            sz->setObjectName("deliverSize");
            sz->addItem("Source", "source");
            sz->addItem("2\u00d7", "2x");
            sz->addItem("UHD", "uhd");
            sz->addItem("HD", "hd");
            connect(sz, &QComboBox::activated, this, [this, sz](int i) { set_deliver("size", sz->itemData(i).toString()); });
            field("Output size", sz, "deliverSizeRow",
                  "The size the files are written at: the source's, twice it, UHD (3840 wide) or HD (1920 wide), "
                  "keeping the picture's shape. A clean resize, never an AI upscale");
        }
        {   // 1.3 (24 Nov 2026): EXR compression; 1.3.2 (28 Nov 2026): every OpenEXR one this build writes, on both
            // routes and for ACES 2065-1 too (deliver/exr.hpp)
            auto* zc = new QComboBox;
            zc->setObjectName("deliverExrCompression");
            for (const rudra::ExrCompression ec : rudra::exr_compressions()) {
                if (!rudra::exr_compression_available(ec)) continue;
                const char* words = "";
                switch (ec) {
                    case rudra::ExrCompression::Zip: words = "ZIP \u00b7 lossless, smaller"; break;
                    case rudra::ExrCompression::Zips: words = "ZIPS \u00b7 lossless, one line a block"; break;
                    case rudra::ExrCompression::Piz: words = "PIZ \u00b7 lossless, best for grain"; break;
                    case rudra::ExrCompression::Rle: words = "RLE \u00b7 lossless, fast"; break;
                    case rudra::ExrCompression::None: words = "None \u00b7 uncompressed"; break;
                    case rudra::ExrCompression::Dwaa: words = "DWAA \u00b7 lossy, small"; break;
                    case rudra::ExrCompression::Dwab: words = "DWAB \u00b7 lossy, small, big blocks"; break;
                    case rudra::ExrCompression::B44: words = "B44 \u00b7 lossy, half float"; break;
                    case rudra::ExrCompression::B44a: words = "B44A \u00b7 lossy, half float, flat areas smaller"; break;
                    case rudra::ExrCompression::Pxr24: words = "PXR24 \u00b7 lossy for float32 (24 bits)"; break;
                }
                zc->addItem(QString::fromUtf8(words), QString::fromLatin1(rudra::exr_compression_id(ec)));
            }
            connect(zc, &QComboBox::activated, this, [this, zc](int i) { set_deliver("exr_compression", zc->itemData(i).toString()); });
            field("EXR compression", zc, "deliverExrCompressionRow",
                  "How the EXR masters are stored: lossless (ZIP, ZIPS, PIZ, RLE, or none) keeps every value; lossy (DWAA, "
                  "DWAB, B44, B44A, PXR24) is much smaller, for reviews rather than the grade. Every OpenEXR reader takes them all");
        }
        auto* keep = new CheckRow("deliverKeepExr", "Keep the EXR masters", "deliverKeepExrHint", "beside the movie", kc);
        keep->setToolTip("Also write the EXR master of every frame: ACEScg float32 with the mask channel, or ACES 2065-1 "
                         "half (ST 2065-4) with the mask in mask/. With the AI fill the movie is made from EXR frames: "
                         "on, the filled frames stay; off, they are removed once the movie is made (1.5)");
        keep->clicked = [this] { set_deliver("keep_exr", deliver_.keep_exr ? "0" : "1"); };
        kcv->addWidget(keep);
        {   // what it writes, in one line, under the choices that decide it
            auto* note = label("", "deliverNote", "small", kc);
            note->setWordWrap(true);
            kcv->addWidget(note);
        }
        fcv_outer->addWidget(kc);
        fcv_outer->addWidget(fcard);
        fcv_outer = column(options,0,12);
        {
            auto next = card(del, 12, 4);
            kc = next.first;
            kcv = next.second;
        }
        kc->setObjectName("deliverExtrasCard");
        kcv->addWidget(label("Extras", {}, "card-head", kc));
        // RUDRA 1.1 priority 3: the reconstruction's mattes for compositing.
        auto* mattes = new CheckRow("deliverMattes", "Write mattes (EXR)", "deliverMattesHint",
                                    "highlight, shadow, changed", kc);
        mattes->setToolTip("Beside each master, <name>.mattes.exr: float channels rudra.highlight and rudra.shadow (how "
                           "much each reconstruction acted), rudra.changed (exactly where the reconstruction differs from "
                           "the baseline), rudra.region (the luminance region, when on) and rudra.paint.N (painted masks). "
                           "Before the grade");
        mattes->clicked = [this] { set_deliver("mattes", deliver_.mattes ? "0" : "1"); };
        kcv->addWidget(mattes);
        // RUDRA 1.1 priority 4: exposure brackets and the preview-to-export check.
        auto* brackets = new CheckRow("deliverBrackets", "Write EV brackets", "deliverBracketsHint",
                                      "\u22122 / 0 / +2 EV", kc);
        brackets->setToolTip("Beside each master, <name>.ev-2.png, .ev+0.png and .ev+2.png: the master as written, "
                             "read back and shown on an SDR screen with diffuse white at 0 EV. The sidecar records how "
                             "far they are from what the viewer showed (preview_vs_export, in 8-bit codes)");
        brackets->clicked = [this] { set_deliver("brackets", deliver_.brackets ? "0" : "1"); };
        kcv->addWidget(brackets);
        fcv_outer->addWidget(kc);
        {   // the AI fill in a card of its own: its switch is the card's head
            auto next = card(del, 12, 4);
            kc = next.first;
            kcv = next.second;
        }
        kc->setObjectName("deliverAiCard");
        // 21 Nov 2026 (user feedback): Deliver has ONE AI fill control, whether the export includes the
        // generated fill. Everything else (the version, the area, the prompt, Preview, Setup, Review and the
        // tuning) is Reconstruct's AI generation card; the viewer's "AI fill" button shows the fill or not.
        auto* ai = new CheckRow("deliverAiFill", "AI Fill Generation (Experimental)", "deliverAiFillHint",
                                "turn on AI generation in Reconstruct first", kc);
        ai->setToolTip("Includes the AI-generated fill in the export, with the settings of Reconstruct \u203a AI "
                       "generation. After the render, the fill fixes its areas in the master in place and keeps the "
                       "originals in <name>_before_aifill (the fill and its review stay in <name>_aifill); "
                       "rudra.generated marks every pixel it invented. Greyed out until AI generation is on in Reconstruct");
        ai->clicked = [this] { set_deliver("ai_fill", deliver_.ai_fill ? "0" : "1"); };
        kcv->addWidget(ai);
        fcv_outer->addWidget(kc);
    }
    auto [ocard, ocv] = card(del, 12, 10);
    ocard->setObjectName("deliverAnalyticOptions");   // the analytic master's own; hidden for the learned source
    ocv->addWidget(label("Analytic master", {}, "card-head", ocard));
    anchor_ = new CheckRow("anchor", "Anchor to source exposure", "anchorHint", "conform", ocard);
    anchor_->clicked = [this] {
        if (!session_.anchor && refuse_under_super_whites(QStringLiteral("Anchor to source exposure"))) return;
        session_.toggle_anchor();
        log(session_.anchor ? "master will anchor to the source exposure"
                            : "master will keep the inverse tone map's own level");
    };
    carry_chroma_ = new CheckRow("carryChroma", "Carry source chroma", "chromaHint", "below the clip", ocard);
    carry_chroma_->clicked = [this] {
        if (!session_.carry_chroma && refuse_under_super_whites(QStringLiteral("Carry source chroma"))) return;
        session_.toggle_carry_chroma();
        log(session_.carry_chroma ? "master will take hue from the source below the clip"
                                  : "master will keep the per-channel expansion's own hue");
    };
    ocv->addWidget(anchor_);
    // The anchor's knee (roadmap 3.3): where on the SDR's code range the
    // per-pixel level match hands over to the frame's hold gain. Live on the
    // viewer while Anchor is on, so what is seen is what the master does.
    {
        auto* w = new QWidget(ocard);
        w->setProperty("role", "slider");
        auto* sv2 = column(w, 0, 6);
        auto* top = new QWidget(w);
        auto* tph = new QHBoxLayout(top);
        tph->setContentsMargins(0, 0, 0, 0);
        tph->setSpacing(4);
        tph->addWidget(label("Anchor knee", {}, "slider-lab"));
        tph->addStretch(1);
        anchor_knee_val_ = label("", "anchorKneeVal", "slider-val");
        tph->addWidget(anchor_knee_val_);
        tph->addWidget(label("code", {}, "unit"));
        sv2->addWidget(top);
        anchor_knee_ = new QSlider(Qt::Horizontal, w);
        anchor_knee_->setObjectName("anchorKnee");
        anchor_knee_->setRange(50, 99);   // 0.50 to 0.99 by 0.01
        sv2->addWidget(anchor_knee_);
        connect(anchor_knee_, &QSlider::valueChanged, this, [this](int n) {
            if (std::lround(session_.anchor_knee * 100.0) == n) return;   // sync_ui, not a move
            session_.set_anchor_knee(n / 100.0);
        });
        ocv->addWidget(w);
    }
    ocv->addWidget(carry_chroma_);
    fcv_outer->addWidget(ocard);

    dv->addWidget(full_cards);

    auto [rendc, form] = card(del, 12, 4);
    form->addWidget(label("Render", {}, "card-head", rendc));
    auto* dir = new QLineEdit(rendc);
    dir->setObjectName("renderDir");
    dir->setPlaceholderText("C:\\Renders\\Shot01");
    auto* mode = new QComboBox(rendc);
    mode->setObjectName("renderMode");
    mode->addItem("Current image", "image");
    mode->addItem("All loaded frames \u2014 sequence", "sequence");
    auto* name = new QLineEdit("master", rendc);
    name->setObjectName("renderName");
    auto* start = new QSpinBox(rendc);
    start->setObjectName("renderStart");
    start->setRange(0, 9999999);
    start->setValue(1001);   // 1.5 final: the VFX start frame (was 1)
    // The timecode and reel a render carries (28 Oct 2026): a movie's own by
    // default; for stills and sequences, a start timecode typed here.
    auto* tcode = new QLineEdit(rendc);
    tcode->setObjectName("renderTimecode");
    tcode->setPlaceholderText("auto");   // 1.2.6: the rule is in the tooltip
    tcode->setToolTip("The first frame's timecode (HH:MM:SS:FF, ;FF for drop frame). Empty: a movie keeps its own; "
                      "stills and sequences get none. Written into the EXR header and the MOV");
    auto* reel = new QLineEdit(rendc);
    reel->setObjectName("renderReel");
    reel->setPlaceholderText("auto");
    reel->setToolTip("The reel name written into the EXR header (reelName) and the MOV, for the conform");
    // The file, as Nuke's Write takes it (29 Oct 2026): one path with the frame
    // number as ####, a Browse… beside it, and Create directories. The folder and
    // name fields stay (hidden) as what Master EXR, the settings and projects read.
    auto* file_row = new QWidget(rendc);
    file_row->setObjectName("renderFileRow");
    auto* frh = new QHBoxLayout(file_row);
    frh->setContentsMargins(0, 0, 0, 0);
    frh->setSpacing(6);
    auto* file = new QLineEdit(file_row);
    file->setObjectName("renderFile");
    file->setPlaceholderText("D:\\Renders\\SH010\\SH010_hdr.####.exr");
    file->setToolTip("Where the render goes, as in Nuke's Write: folder, name, #### for the frame number (or %04d), "
                     "extension. The files are written into that folder; nothing there is ever replaced");
    auto* browse = new QPushButton("Browse\u2026", file_row);
    browse->setObjectName("renderBrowse");
    browse->setToolTip("Choose the folder and the name");
    frh->addWidget(file, 1);
    frh->addWidget(browse);
    auto* mkdirs = new QCheckBox("Create directories", rendc);
    mkdirs->setObjectName("renderCreateDirs");
    mkdirs->setChecked(QSettings().value("deliver/createDirs", true).toBool());
    mkdirs->setToolTip("Make the folder in the path when it is not there yet (Nuke's create directories); off: a "
                       "missing folder stops the render");
    connect(mkdirs, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue("deliver/createDirs", on); });
    for (const auto& [text, field] : std::vector<std::pair<QString, QWidget*>>{
             {"File", file_row}, {"Render folder", dir}, {"Output", mode}, {"Render name", name}, {"Start frame", start},
             {"Start timecode", tcode}, {"Reel", reel}}) {
        auto* l = label(text, {}, "note", rendc);
        l->setObjectName((field == file_row ? QStringLiteral("renderFile") : field->objectName()) + "Label");
        form->addWidget(l);
        form->addWidget(field);
        form->addSpacing(2);
        if (field == mode || field == dir || field == name) {
            l->hide();
            field->hide();
        }
        if (field == file_row) {
            // 1.5 final (Ahmed, 5 Dec: "one place to render"): in Full the shot renders from Batch, into Batch's folder,
            // as <folder>/<shot>/<shot>.####.exr; this line says where, and the path above is Simple's own.
            auto* where = new QWidget(rendc);
            where->setObjectName("renderWhere");
            auto* wh = new QHBoxLayout(where);
            wh->setContentsMargins(0, 0, 0, 0);
            wh->setSpacing(8);
            auto* wtext = new ElideLabel({}, "renderWhereText", "note", Qt::ElideMiddle, where);
            wh->addWidget(wtext, 1);
            auto* wgo = new QPushButton(QStringLiteral("Queue \u203a"), where);
            wgo->setObjectName("renderWhereBatch");
            wgo->setToolTip(QStringLiteral("The render folder is set on the Queue tab, for every shot"));
            connect(wgo, &QPushButton::clicked, this, [this] { open_batch(); });
            wh->addWidget(wgo);
            where->hide();
            form->addWidget(where);
            form->addWidget(mkdirs);
            // 1.5: the frames a sequence or movie render takes: the whole shot, or the timeline's in to out
            auto* rlab = label(QStringLiteral("Frames"), {}, "note", rendc);
            rlab->setObjectName("renderRangeLabel");
            auto* range = new QComboBox(rendc);
            range->setObjectName("renderRange");
            range->addItem(QStringLiteral("Whole shot"), QStringLiteral("all"));
            range->addItem(QStringLiteral("In to out (the timeline's)"), QStringLiteral("inout"));
            range->setCurrentIndex(QSettings().value("deliver/range", "all").toString() == "inout" ? 1 : 0);
            range->setToolTip(QStringLiteral("Render the whole shot, or only the frames between the timeline's in and out "
                                             "points (I and O). The frame numbers stay the shot's own: in at frame 24 "
                                             "writes from Start frame + 24"));
            connect(range, &QComboBox::currentIndexChanged, this, [this, range](int) {
                QSettings().setValue("deliver/range", range->currentData().toString());
                sync_deliver();
            });
            form->addWidget(rlab);
            form->addWidget(range);
            // 1.2.6: the QC report beside every render (qc_report.hpp), on unless turned off
            auto* qc = new QCheckBox("Write a QC report (HTML)", rendc);
            qc->setObjectName("renderQcReport");
            qc->setChecked(QSettings().value("deliver/qcReport", true).toBool());
            qc->setToolTip("Beside the files: <name>.qc.html, one page with MaxCLL / MaxFALL per frame, the invented and "
                           "reconstructed shares, the checks (Pass or Review, and why), the source and every setting");
            connect(qc, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue("deliver/qcReport", on); });
            form->addWidget(qc);
            form->addSpacing(2);
        }
    }
    // The path and the hidden fields follow each other.
    connect(file, &QLineEdit::editingFinished, this, [this] { render_file_edited(); });
    connect(browse, &QPushButton::clicked, this, [this] { browse_render_file(); });
    // The folder or name changed (a project, a test, the settings): the path and the note follow.
    for (auto* e : {dir, name}) connect(e, &QLineEdit::textChanged, this, [this] { sync_deliver(); });
    connect(start, &QSpinBox::valueChanged, this, [this] { sync_deliver(); });
    connect(mode, &QComboBox::currentIndexChanged, this, [this, mode](int) {
        const QString m = mode->currentData().toString();
        if (m == "image" && deliver_.output != "still") set_deliver("output", "still");
        else if (m == "sequence" && deliver_.output == "still") set_deliver("output", "sequence");
    });
    auto* small = label("Sequence uses loaded frame order and the current grade for every frame. Nothing is ever "
                        "replaced.",
                        {}, "small", rendc);
    small->setWordWrap(true);
    small->setObjectName("renderHint");
    form->addWidget(small);
    small->hide();   // 1.2.6: said on the Render card's tooltip instead
    rendc->setToolTip(small->text());
    {   // 1.2.6 (user feedback: too much text in Deliver): Start frame, timecode and reel are
        // rarely changed; they fold away behind one button, remembered, as AI fill's Advanced does.
        auto* fold = new QPushButton(rendc);
        fold->setObjectName("renderMore");
        fold->setCheckable(true);
        fold->setFixedHeight(26);
        fold->setToolTip("The first frame's number, its timecode and the reel name");
        auto* more = new QWidget(rendc);
        more->setObjectName("renderMoreBox");
        auto* mv = column(more, 0, 2);
        for (const char* id : {"renderStartLabel", "renderStart", "renderTimecodeLabel", "renderTimecode",
                               "renderReelLabel", "renderReel"})
            if (auto* x = rendc->findChild<QWidget*>(id)) {
                form->removeWidget(x);
                mv->addWidget(x);
            }
        const int at = form->indexOf(rendc->findChild<QWidget*>("renderQcReport")) + 1;   // under File, Create directories, QC
        form->insertWidget(at, fold);
        form->insertWidget(at + 1, more);
        const bool open = QSettings().value("deliver/renderMoreOpen", false).toBool();
        auto title = [fold](bool on) {
            fold->setText(on ? QStringLiteral("Frame number, timecode, reel \u25BE")
                             : QStringLiteral("Frame number, timecode, reel \u25B8"));
        };
        fold->setChecked(open);
        title(open);
        more->setVisible(open);
        connect(fold, &QPushButton::toggled, this, [more, title](bool on) {
            more->setVisible(on);
            title(on);
            QSettings().setValue("deliver/renderMoreOpen", on);
        });
    }
    auto* status = label("", "renderStatus", "render-status", rendc);
    status->setWordWrap(true);
    status->hide();
    form->addWidget(status);
    {   // 1.3.2 (user request): this render's progress, apart from the Batch queue (MainWindow::render_progress)
        auto* prow = new QWidget(rendc);
        prow->setObjectName("renderProgressRow");
        auto* ph = new QHBoxLayout(prow);
        ph->setContentsMargins(0, 2, 0, 2);
        ph->setSpacing(6);
        auto* bar = new QProgressBar(prow);
        bar->setObjectName("renderProgress");
        bar->setRange(0, 1);
        bar->setValue(0);
        bar->setTextVisible(true);
        bar->setFixedHeight(18);
        ph->addWidget(bar, 1);
        auto* stop = new QPushButton("Stop", prow);
        stop->setObjectName("renderStop");
        stop->setToolTip("Stop after the frame being written; the frames already written stay");
        stop->setFixedHeight(22);
        connect(stop, &QPushButton::clicked, this, [this] { stop_render(); });
        ph->addWidget(stop);
        auto* open = new QPushButton("Open folder", prow);
        open->setObjectName("renderOpenFolder");
        open->setFixedHeight(22);
        open->hide();
        connect(open, &QPushButton::clicked, this, [open] {
            const QString f = open->property("folder").toString();
            if (!f.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(f));
        });
        ph->addWidget(open);
        prow->hide();
        form->addWidget(prow);
    }
    auto* acts = new QWidget(rendc);
    auto* ah = new QHBoxLayout(acts);
    ah->setContentsMargins(0, 6, 0, 0);
    ah->setSpacing(8);
    btn_reprocess_ = new QPushButton("Reprocess", acts);
    btn_reprocess_->setObjectName("btnReprocess");
    btn_master_ = new QPushButton("Master EXR", acts);
    btn_master_->setObjectName("btnMaster");
    btn_master_->setProperty("role", "primary");
    connect(btn_reprocess_, &QPushButton::clicked, this, [this] {
        if (!frames_.empty()) step_to(current_);
    });
    connect(btn_master_, &QPushButton::clicked, this, [this] { run("master"); });
    ah->addWidget(btn_reprocess_, 1);
    ah->addWidget(btn_master_, 1);
    form->addWidget(acts);
    // 1.5 final (every render starts in Batch): in Full, Master EXR and Reprocess leave the tab (the M key still renders
    // the shot on screen at once); Add to Batch is its one button, and Batch renders. Simple's Deliver step keeps its
    // one Render (sync_simple).
    acts->setObjectName("deliverActs");
    auto* batch_add = new QPushButton("Add to Queue", rendc);
    batch_add->setObjectName("btnBatchAdd");
    batch_add->setProperty("role", "primary");
    batch_add->setToolTip("Add this shot to Queue with these settings (Ctrl+B); Queue renders it, analytic or learned");
    connect(batch_add, &QPushButton::clicked, this, [this] { run("batch-add"); });
    form->addWidget(batch_add);
    auto* destination = styled("studioDestination");
    column(destination)->addWidget(rendc);
    dv->addWidget(destination);
    auto* n3 = label("Stills, sequences and MOVs render here. HDR10 and HLG movies are on the toolbar's Export sheet; "
                     "the learned ACES 2.0 master window (Ctrl+Shift+E) adds 16-bit TIFFs and a preview.",
                     {}, "note-p", del);
    n3->setTextFormat(Qt::RichText);
    n3->setWordWrap(true);
    n3->setToolTip(n3->text());   // 1.2.6: one line; the whole note on hover
    n3->setText(QStringLiteral("HDR10 and HLG movies: File \u203a Export\u2026"));
    notes_.push_back(n3);
    dv->addWidget(n3);
    n3->setProperty("keep", true);   // one short line: it stays
    // 1.2.6 (user feedback: a cleaner UI): the explanations under the cards (the curve's, the
    // reconstruction's, the regions') become the tooltip of the card they explain.
    for (QWidget* nw : notes_) {
        auto* n = qobject_cast<QLabel*>(nw);
        if (!n || n->property("keep").toBool() || !n->parentWidget() || !n->parentWidget()->layout()) continue;
        QLayout* l = n->parentWidget()->layout();
        const int at = l->indexOf(n);
        QWidget* before = at > 0 && l->itemAt(at - 1) ? l->itemAt(at - 1)->widget() : nullptr;
        if (!before) continue;
        const QString plain = QTextDocumentFragment::fromHtml(n->text()).toPlainText();
        before->setToolTip(before->toolTip().isEmpty() ? plain : before->toolTip() + QStringLiteral("\n\n") + plain);
    }
    // 1.2.6 (user feedback: too much text in Deliver): a switch's line under its name goes to
    // its tooltip; the name says what it does, the tooltip how.
    for (auto* w : del->findChildren<QWidget*>()) {
        auto* row = dynamic_cast<CheckRow*>(w);
        if (!row || !row->hint() || row->hint()->text().isEmpty()) continue;
        if (row->toolTip().isEmpty()) row->setToolTip(row->hint()->text());
        row->hint()->hide();
    }
    dv->addStretch(1);   // the Output card's rows come and go: spare height goes below, not between the cards
    pages->addWidget(del);
    pages_.push_back(del);

    // Check (Simple, 29 Oct 2026): the frame in four numbers, the reference stills;
    // the scopes show in their column beside the picture while this tab is on.
    {
        auto* chk = ctl();
        chk->setObjectName("checkPage");
        auto* cv = column(chk, 0, 12);
        cv->addWidget(label("Check", {}, "title", chk));
        auto [sc, scv] = card(chk, 12, 4);
        sc->setObjectName("checkSummary");
        auto* head = new QWidget(sc);
        auto* hh = new QHBoxLayout(head);
        hh->setContentsMargins(0, 0, 0, 4);
        hh->addWidget(label("This frame", {}, "card-head"));
        hh->addStretch(1);
        hh->addWidget(label("measured", "checkSource", "note"));
        hh->addWidget(label(QStringLiteral("Read-only"), {}, "ro-tag", head), 0, Qt::AlignVCenter);   // 1.2.6
        sc->setProperty("kind", "info");
        scv->addWidget(head);
        for (const auto& [k, id, tip] : std::vector<std::tuple<QString, QString, QString>>{
                 {"Peak", "checkPeak", "The brightest pixel of the HDR, in nits"},
                 {"Average", "checkAverage", "The frame's average light (what MaxFALL counts), in nits"},
                 {"Brighter than SDR white", "checkAbove", "The share of the frame above diffuse white (203 nits): the light the SDR could not hold"},
                 {"Outside P3-D65", "checkGamut", "The share of pixels outside the P3-D65 gamut an HDR10 or Dolby Vision master is graded in"}}) {
            auto* val = label("\u2014", id, "value");
            auto* r = row(k, val);
            r->setToolTip(tip);
            scv->addWidget(r);
        }
        cv->addWidget(sc);
        auto* rrow = new QWidget(chk);
        auto* rh = new QHBoxLayout(rrow);
        rh->setContentsMargins(0, 0, 0, 0);
        rh->setSpacing(8);
        auto* grab = new QPushButton("Grab still", rrow);
        grab->setObjectName("checkGrab");
        grab->setToolTip("Keep this frame as a reference, to compare other frames and shots with (Ctrl+Alt+G)");
        connect(grab, &QPushButton::clicked, this, [this] { run("still-grab"); });
        auto* cmp = new QPushButton("Compare", rrow);
        cmp->setObjectName("checkCompare");
        cmp->setCheckable(true);
        cmp->setToolTip("Hold B or use View \u25be Wipe to see the last still beside this frame");
        connect(cmp, &QPushButton::clicked, this, [this](bool on) { set_reference_compare(on); });
        rh->addWidget(grab, 1);
        rh->addWidget(cmp, 1);
        cv->addWidget(rrow);
        auto* note = label("The scopes are beside the picture. Hold B for the original SDR; View \u25be has the wipe, "
                           "what changed and false colour.", "checkNote", "small", chk);
        note->setWordWrap(true);
        cv->addWidget(note);
        cv->addStretch(1);
        pages->addWidget(chk);
        pages_.push_back(chk);
    }
    v->addWidget(panels_);

    // ── this frame ──
    auto* stats = styled("frameStats", "card");
    auto* fv = column(stats, 12, 6);
    // 1.2.6: measured, not set: drawn as a read-only card
    auto* stats_head = info_head(QStringLiteral("This frame \u00b7 measured"),
                                 QStringLiteral("Measured from the frame on screen; nothing here is set by hand. "
                                                "Click the title for every number"),
                                 stats);
    fv->addWidget(stats_head);
    // 1.2.6: folded, one line (the numbers most read); open, every row. Remembered.
    auto* summary = label(QStringLiteral("\u2014"), "frameSummary", "note", stats);
    summary->setWordWrap(true);
    fv->addWidget(summary);
    std::vector<QWidget*> stats_body;
    for (const char* id : {"measA", "measB"}) {
        auto* ms = styled(id, "ms");
        column(ms);
        fv->addWidget(ms);
        stats_body.push_back(ms);
    }
    clip_bar_ = new ClipBar(stats);
    clip_bar_->hide();   // until a frame is measured
    fv->addWidget(clip_bar_);
    v->addWidget(stats);
    {
        auto* glyph = label({}, "frameStatsFold", "note", stats_head);
        static_cast<QHBoxLayout*>(stats_head->layout())->insertWidget(2, glyph);   // after the title
        new FoldOnClick(stats_head, glyph, stats_body, {summary}, QStringLiteral("ui/frameStatsOpen"), false);
    }

    // ── scopes, each a card ──
    scopes_ = styled("scopes", "scopes");
    auto* sv = column(scopes_, 0, 12);
    const struct { const char* title; const char* note; const char* id; int h; const char* tip; } scopes[] = {
        // 14 Nov 2026: short enough for one line in the scopes column (they wrapped); the long form is the tooltip.
        {"Waveform", "nits \u00b7 log", "wave", 112, "Luma percentile in absolute nits, log scale"},
        {"Histogram", "nits \u00b7 stops", "hist", 84, "Absolute nits in log2 stops, with the dynamic range (DW)"},
        {"Vectorscope", "Rec.2020", "vector", 0, ""}};
    for (const auto& s : scopes) {
        auto [sc, scv] = card(scopes_, 12, 8);
        auto* head = new QWidget(sc);
        auto* hh = new QHBoxLayout(head);
        hh->setContentsMargins(0, 0, 0, 0);
        hh->addWidget(label(s.title, {}, "card-head"));
        hh->addStretch(1);
        auto* sub = label(s.note, {}, "note");
        if (*s.tip) sub->setToolTip(s.tip);
        hh->addWidget(sub);
        scv->addWidget(head);
        auto* plot = styled({}, "plot");
        auto* pl = column(plot);
        if (s.h > 0) {
            auto* area = new ScopePlot(s.id, QString(s.id) == "wave" ? ScopePlot::Kind::Waveform
                                                                      : ScopePlot::Kind::Histogram,
                                       s.h, plot);
            (QString(s.id) == "wave" ? wave_ : hist_) = area;
            pl->addWidget(area);
        } else {
            vector_ = new VectorscopeView(plot);
            pl->addWidget(vector_);
        }
        scv->addWidget(plot);
        sv->addWidget(sc);
    }
    {   // The colorist's QC of the learned frame: RGB parade on the PQ scale, and gamut (28 Oct 2026 review).
        auto [pc, pcv] = card(scopes_, 12, 8);
        pc->setObjectName("paradeCard");
        auto* head = new QWidget(pc);
        auto* hh = new QHBoxLayout(head);
        hh->setContentsMargins(0, 0, 0, 0);
        hh->addWidget(label("RGB parade", {}, "card-head"));
        hh->addStretch(1);
        hh->addWidget(label("Rec.2020 \u00b7 PQ \u00b7 gamut", {}, "note"));
        pcv->addWidget(head);
        parade_ = new ParadeView(pc);
        pcv->addWidget(parade_);
        sv->addWidget(pc);
    }
    // (the scopes go in their own column beside the viewer: build_ui)

    // (1.5: the Log is its own panel along the bottom of the window: build_ui, log_panel.hpp)
    v->addStretch(1);
    scroll->setWidget(col);
    pin_column(scroll, col);
    rv->addWidget(scroll, 1);
    // 1.5 final (second design audit): the shot's render at the foot of the inspector, named by what it makes
    // ("Render HDR10 · 1,000 nits"); the Deliver tab says how.
    {
        auto* foot = new QWidget(rail);
        foot->setObjectName("inspectorFoot");
        auto* fh = new QHBoxLayout(foot);
        fh->setContentsMargins(14, 8, 14, 14);
        insp_render_ = new QPushButton(QStringLiteral("Add to Queue"), foot);
        insp_render_->setObjectName("inspectorRender");
        insp_render_->setProperty("role", "primary-big");
        insp_render_->setFixedHeight(44);
        insp_render_->setCursor(Qt::PointingHandCursor);
        insp_render_->setToolTip(QStringLiteral("Add this shot to Queue with the Deliver tab's settings (Ctrl+B); Queue renders it"));
        connect(insp_render_, &QPushButton::clicked, this, [this] { run("batch-add"); });
        fh->addWidget(insp_render_);
        rv->addWidget(foot);
    }
    return rail;
}

QWidget* MainWindow::build_pipe() {
    auto* pipe = styled("pipe", "pipe");
    pipe->setFixedHeight(30);
    auto* h = new QHBoxLayout(pipe);
    h->setContentsMargins(12, 0, 12, 0);
    h->setSpacing(8);
    // 14 Nov 2026: every part elides instead of being cut mid-word ("SDR 1C", "— clippe"); hover for the whole.
    // The two side readouts give way first (Ignored: they take what the pipeline leaves).
    auto side = [&](const char* id, Qt::Alignment align) {
        auto* l = new ElideLabel("\u2014", id, "pipe-s", Qt::ElideRight, pipe);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        l->setMinimumWidth(56);   // 15 Nov 2026: they give way first, but never vanish (a 1600 px window on Deliver squeezed them to 0)
        l->setAlignment(align | Qt::AlignVCenter);
        h->addWidget(l, 1);
    };
    side("statusMask", Qt::AlignLeft);
    auto seg = [&](const QString& id, const QString& text) -> QLabel* {
        auto* b = new ElideLabel(text, id, "pipe-b", Qt::ElideRight, pipe);
        h->addWidget(b);
        return b;
    };
    auto arrow = [&] { h->addWidget(label("\u203a", {}, "pipe-arrow", pipe)); };
    seg("pipeIn", "sRGB \u00b7 Rec.709");
    arrow();
    seg("pipeWorking", "scene-linear \u00b7 203 nits = 1.0");
    arrow();
    view_transform_ = seg("viewTransform", "exposure + clip \u00b7 203 nits");
    arrow();
    // RUDRA 1.1 priority 4: what the viewer writes to the display (transfer, primaries, white).
    seg("pipeDisplay", QString::fromStdString(display_signal_text(DisplayTarget::sdr(), 203.0)));
    arrow();
    seg("pipeMaster", "ACES 2065-1 EXR, float32");
    auto* warn = new ElideLabel("", "pipeWarn", {}, Qt::ElideRight, pipe);
    warn->hide();
    h->addWidget(warn);
    side("statusTime", Qt::AlignRight);
    return pipe;
}

// ── 1.5 final (6 Dec 2026, approved canvas "Picture only with floating widgets") ──
// In Picture only a glass rail of icons sits on the picture's left edge; each icon opens a panel as a floating,
// see-through widget. The widgets hold the panels' own cards (moved in while Picture only is on, back when it ends),
// so a change in one is a change in the other; the AI fill prompt is a one-line mirror of Reconstruct's prompt.
// Frameless tool windows: the native viewer covers any widget placed over it.
namespace {
QIcon rail_icon(const QString& kind) {
    QPixmap pm(QSize(40, 40));
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(40.0 / 24.0, 40.0 / 24.0);
    QPen pen(theme_colour(QStringLiteral("ink-2")), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);   // 15 Dec 2026: the theme's ink
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    if (kind == "look") {   // sliders
        p.drawLine(QPointF(4, 6), QPointF(14, 6)); p.drawLine(QPointF(18, 6), QPointF(20, 6));
        p.drawLine(QPointF(4, 12), QPointF(8, 12)); p.drawLine(QPointF(12, 12), QPointF(20, 12));
        p.drawLine(QPointF(4, 18), QPointF(16, 18));
        p.drawEllipse(QPointF(16, 6), 2, 2); p.drawEllipse(QPointF(10, 12), 2, 2); p.drawEllipse(QPointF(18, 18), 2, 2);
    } else if (kind == "health") {   // 15 Dec 2026: Picture health wears the approved Compression icon, a ramp broken into steps
        p.drawRoundedRect(QRectF(3, 3, 18, 18), 3, 3);
        QPainterPath path(QPointF(3, 16));
        path.lineTo(9, 16); path.lineTo(9, 12); path.lineTo(15, 12); path.lineTo(15, 8); path.lineTo(21, 8);
        p.drawPath(path);
        p.setOpacity(0.45);
        p.drawLine(QPointF(9, 16), QPointF(9, 21)); p.drawLine(QPointF(15, 12), QPointF(15, 21));
        p.setOpacity(1.0);
    } else if (kind == "highlights") {   // a sun
        p.drawEllipse(QPointF(12, 12), 4, 4);
        for (int i = 0; i < 8; ++i) {
            const double a = i * 3.14159265358979323846 / 4.0;
            p.drawLine(QPointF(12 + 7 * std::cos(a), 12 + 7 * std::sin(a)), QPointF(12 + 9.5 * std::cos(a), 12 + 9.5 * std::sin(a)));
        }
    } else if (kind == "scope") {   // bars
        const double xs[5] = {5, 9, 13, 17, 21}, tops[5] = {12, 7, 10, 5, 13};
        for (int i = 0; i < 5; ++i) p.drawLine(QPointF(xs[i], 20), QPointF(xs[i], tops[i]));
    } else if (kind == "ai") {   // a sparkle
        QPainterPath path(QPointF(12, 3));
        path.lineTo(13.8, 8.2); path.lineTo(19, 10); path.lineTo(13.8, 11.8); path.lineTo(12, 17);
        path.lineTo(10.2, 11.8); path.lineTo(5, 10); path.lineTo(10.2, 8.2); path.closeSubpath();
        p.drawPath(path);
        p.drawLine(QPointF(19, 16), QPointF(19, 22)); p.drawLine(QPointF(16, 19), QPointF(22, 19));
    } else {   // the panels
        p.drawRoundedRect(QRectF(3, 4, 18, 16), 2, 2);
        p.drawLine(QPointF(8, 4), QPointF(8, 20)); p.drawLine(QPointF(16, 4), QPointF(16, 20));
    }
    return QIcon(pm);
}
}  // namespace

void MainWindow::build_picture_widgets() {
    if (qEnvironmentVariableIsSet("RUDRA_NO_PICTURE_WIDGETS")) return;   // 6 Dec 2026: to tell a crash apart
    QSettings st;
    auto make = [this, &st](const QString& id, const QString& title, int key, int width) -> FloatPanel& {
        FloatPanel& f = floats_[id];
        f.win = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint);
        f.win->setObjectName(QStringLiteral("float_") + id);
        f.win->setAttribute(Qt::WA_TranslucentBackground, true);
        f.win->setAttribute(Qt::WA_ShowWithoutActivating, true);
        auto* outer = new QVBoxLayout(f.win);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSizeConstraint(QLayout::SetFixedSize);   // the window is its card's size
        auto* card = new QWidget(f.win);
        card->setObjectName("floatCard");
        card->setAttribute(Qt::WA_StyledBackground, true);
        card->setFixedWidth(width);
        outer->addWidget(card);
        auto* cv = new QVBoxLayout(card);
        cv->setContentsMargins(14, 12, 14, 14);
        cv->setSpacing(10);
        auto* head = new QWidget(card);
        head->setObjectName("floatHead");
        auto* hh = new QHBoxLayout(head);
        hh->setContentsMargins(0, 0, 0, 0);
        hh->setSpacing(8);
        auto* t = new QLabel(title, head);
        t->setObjectName("floatTitle");
        hh->addWidget(t);
        head->setToolTip(tr("Drag to move  ·  Ctrl+%1").arg(key));
        hh->addStretch(1);
        auto* close = new QPushButton(QStringLiteral("\u00d7"), head);
        close->setObjectName("floatClose");
        close->setFixedSize(22, 22);
        close->setAccessibleName(tr("Close %1").arg(title));
        close->setToolTip(tr("Close  ·  Ctrl+%1").arg(key));
        close->setCursor(Qt::PointingHandCursor);
        close->setFocusPolicy(Qt::NoFocus);
        connect(close, &QPushButton::clicked, this, [this, id] { toggle_picture_widget(id); });
        hh->addWidget(close);
        head->setCursor(Qt::SizeAllCursor);
        head->setProperty("floatDrag", id);
        head->installEventFilter(this);
        cv->addWidget(head);
        f.body = new QVBoxLayout;
        f.body->setContentsMargins(0, 0, 0, 0);
        f.body->setSpacing(10);
        cv->addLayout(f.body);
        f.open = st.value(QStringLiteral("pictureWidgets/%1/open").arg(id), id == "look" || id == "ai").toBool();
        f.at = st.value(QStringLiteral("pictureWidgets/%1/at").arg(id), QPoint(-1, -1)).toPoint();
        f.win->hide();
        return f;
    };
    make(QStringLiteral("look"), QStringLiteral("Light"), 1, 336);
    make(QStringLiteral("health"), QStringLiteral("Picture health"), 2, 304);
    make(QStringLiteral("highlights"), QStringLiteral("Highlights"), 3, 304);
    {
        FloatPanel& ai = make(QStringLiteral("ai"), QStringLiteral("AI Fill"), 5, 480);
        auto* row = new QWidget(ai.win);
        auto* rh = new QHBoxLayout(row);
        rh->setContentsMargins(0, 0, 0, 0);
        rh->setSpacing(8);
        float_prompt_ = new QLineEdit(row);
        float_prompt_->setObjectName("floatPrompt");
        float_prompt_->setPlaceholderText(QStringLiteral("Describe the highlight\u2026"));
        float_prompt_->setToolTip(QStringLiteral("Reconstruct \u203a AI generation's prompt, here on one line; Enter keeps it"));
        connect(float_prompt_, &QLineEdit::editingFinished, this, [this] {
            const QString t = float_prompt_->text();
            if (auto* pe = findChild<QPlainTextEdit*>("deliverAiPromptHighlight"); pe && pe->toPlainText() != t) {
                const QSignalBlocker b(pe);
                pe->setPlainText(t);
            }
            set_deliver("ai_prompt_highlight", t);
        });
        rh->addWidget(float_prompt_, 1);
        auto* pv = new QPushButton(QStringLiteral("Preview"), row);
        pv->setObjectName("floatPromptPreview");
        pv->setToolTip(QStringLiteral("Fill the frame at the playhead with this prompt and show it (Reconstruct \u203a AI generation has every setting)"));
        connect(pv, &QPushButton::clicked, this, [this] {
            emit float_prompt_->editingFinished();
            preview_genfill();
        });
        rh->addWidget(pv);
        ai.body->addWidget(row);
    }

    // the rail
    widget_rail_ = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint);
    widget_rail_->setObjectName("widgetRail");
    widget_rail_->setAttribute(Qt::WA_TranslucentBackground, true);
    widget_rail_->setAttribute(Qt::WA_ShowWithoutActivating, true);
    auto* ro = new QVBoxLayout(widget_rail_);
    ro->setContentsMargins(0, 0, 0, 0);
    ro->setSizeConstraint(QLayout::SetFixedSize);
    auto* rc = new QWidget(widget_rail_);
    rc->setObjectName("railCard");
    rc->setAttribute(Qt::WA_StyledBackground, true);
    ro->addWidget(rc);
    auto* rv = new QVBoxLayout(rc);
    rv->setContentsMargins(6, 6, 6, 6);
    rv->setSpacing(4);
    const struct { const char* id; const char* tip; } items[] = {
        {"look", "Light (Ctrl+1)"}, {"health", "Picture health (Ctrl+2)"}, {"highlights", "Highlights (Ctrl+3)"},
        {"scope", "Waveform (Ctrl+4, or S)"}, {"ai", "AI fill prompt (Ctrl+5)"}};
    int key = 1;
    for (const auto& it : items) {
        const QString id = QString::fromLatin1(it.id);
        auto* b = new QPushButton(rc);
        b->setObjectName(QStringLiteral("rail_") + id);
        b->setCheckable(true);
        b->setFixedSize(40, 40);
        b->setIcon(rail_icon(id));
        b->setIconSize(QSize(20, 20));
        b->setToolTip(QString::fromLatin1(it.tip));
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QPushButton::clicked, this, [this, id] { toggle_picture_widget(id); });
        rv->addWidget(b);
        rail_btns_[id] = b;
        auto* a = new QAction(QString::fromLatin1(it.tip).section(' ', 0, -2), this);
        a->setObjectName(QStringLiteral("act:widget-") + id);
        a->setShortcut(QKeySequence(QStringLiteral("Ctrl+%1").arg(key++)));
        a->setShortcutContext(Qt::ApplicationShortcut);   // the widgets are windows of their own
        connect(a, &QAction::triggered, this, [this, id] {
            if (!picture_only_) {   // from the panels: into Picture only, with that widget open
                set_picture_only(true);
                if (!picture_widget_open(id)) toggle_picture_widget(id);
                return;
            }
            toggle_picture_widget(id);
        });
        addAction(a);
    }
    auto* rule = new QFrame(rc);
    rule->setObjectName("railRule");
    rule->setFixedHeight(1);
    rv->addWidget(rule);
    auto* back = new QPushButton(rc);
    back->setObjectName("rail_panels");
    back->setFixedSize(40, 40);
    back->setIcon(rail_icon(QStringLiteral("panels")));
    back->setIconSize(QSize(20, 20));
    back->setToolTip(QStringLiteral("Panels (Tab)"));
    back->setFocusPolicy(Qt::NoFocus);
    connect(back, &QPushButton::clicked, this, [this] { set_picture_only(false); });
    rv->addWidget(back);
    widget_rail_->hide();
}

bool MainWindow::picture_widget_open(const QString& id) const {
    if (id == QLatin1String("scope")) return scopes_wanted();
    const auto it = floats_.find(id);
    return it != floats_.end() && it->second.open;
}

void MainWindow::toggle_picture_widget(const QString& id) {
    if (id == QLatin1String("scope")) {   // the floating waveform: the Scopes button's choice
        if (workspace_ == "simple") {
            simple_scopes_ = !scopes_wanted();
            sync_ui();
        } else {
            run("scopes");
        }
        return;
    }
    auto it = floats_.find(id);
    if (it == floats_.end()) return;
    it->second.open = !it->second.open;
    QSettings().setValue(QStringLiteral("pictureWidgets/%1/open").arg(id), it->second.open);
    if (id == QLatin1String("ai") && it->second.open && float_prompt_) {   // the prompt as Reconstruct has it
        if (auto* pe = findChild<QPlainTextEdit*>("deliverAiPromptHighlight")) float_prompt_->setText(pe->toPlainText());
    }
    place_picture_widgets();
}

void MainWindow::dock_picture_widgets(bool into_floats) {
    static const std::vector<std::pair<const char*, std::vector<const char*>>> kCards = {
        {"look", {"acesTrimsCard", "sourceCurveRow", "recReconCard"}}, {"health", {"recHealthCard"}}, {"highlights", {"recHighlightsCard"}}};
    for (const auto& [fid, names] : kCards) {
        FloatPanel& f = floats_[QString::fromLatin1(fid)];
        if (!f.win || !f.body) continue;
        if (into_floats) {
            if (!f.homes.empty()) continue;
            for (const char* n : names) {
                QWidget* w = findChild<QWidget*>(QLatin1String(n));
                if (!w || !w->parentWidget()) continue;
                auto* lay = qobject_cast<QBoxLayout*>(w->parentWidget()->layout());
                if (!lay) continue;
                FloatPanel::Home h;
                h.w = w;
                h.parent = w->parentWidget();
                h.index = lay->indexOf(w);
                h.hidden = w->isHidden();
                lay->removeWidget(w);
                w->setParent(f.body->parentWidget());
                w->setProperty("floating", true);
                f.body->addWidget(w);
                w->show();
                f.homes.push_back(h);
            }
        } else {
            for (auto h = f.homes.rbegin(); h != f.homes.rend(); ++h) {
                if (!h->w || !h->parent) continue;
                f.body->removeWidget(h->w);
                h->w->setParent(h->parent);
                h->w->setProperty("floating", false);
                if (auto* lay = qobject_cast<QBoxLayout*>(h->parent->layout())) lay->insertWidget(std::max(0, h->index), h->w);
                h->w->setVisible(!h->hidden);
            }
            f.homes.clear();
        }
    }
}

void MainWindow::place_picture_widgets() {
    if (!widget_rail_) return;
    QWidget* vb = findChild<QWidget*>("viewer");
    QWidget* page = viewer_stack_ ? viewer_stack_->currentWidget() : nullptr;
    const bool on_picture = page && page != pixel_scan_ && page != dead_view_ && page != live_scan_;
    const bool base = picture_only_ && vb && isVisible() && !isMinimized() && body_stack_ && body_stack_->currentIndex() == 0 &&
                      on_picture && vb->isVisible();
    for (auto& [id, b] : rail_btns_) {
        const QSignalBlocker blk(b);
        b->setChecked(picture_widget_open(id));
    }
    QWidget* area = viewer_stack_ ? static_cast<QWidget*>(viewer_stack_) : this;
    if (!base) {
        widget_rail_->hide();
        for (auto& [id, f] : floats_) if (f.win) f.win->hide();
        return;
    }
    widget_rail_->adjustSize();
    const QSize rs = widget_rail_->size();
    widget_rail_->move(area->mapToGlobal(QPoint(14, std::max(0, (area->height() - rs.height()) / 2))));
    if (!widget_rail_->isVisible()) widget_rail_->show();
    widget_rail_->raise();
    for (auto& [id, f] : floats_) {
        if (!f.win) continue;
        if (!f.open) {
            f.win->hide();
            continue;
        }
        f.win->adjustSize();
        const QSize sz = f.win->size();
        const int max_x = std::max(0, area->width() - sz.width()), max_y = std::max(0, area->height() - sz.height());
        QPoint at = f.at;
        if (at.x() < 0) {
            if (id == "look") at = QPoint(76, 16);
            else if (id == "health") at = QPoint(76, 330);
            else if (id == "highlights") at = QPoint(412, 16);
            else at = QPoint((area->width() - sz.width()) / 2, area->height() - sz.height() - 130);   // the prompt
        }
        at = QPoint(std::clamp(at.x(), 0, max_x), std::clamp(at.y(), 0, max_y));
        f.win->move(area->mapToGlobal(at));
        if (!f.win->isVisible()) f.win->show();
        f.win->raise();
    }
}

}  // namespace rudra::app
