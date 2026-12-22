// Preserve QSlider's hit testing, keyboard, accessibility and value mapping.
class StudioSliderPaint final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* target, QEvent* event) override {
        if (event->type() != QEvent::Paint) return false;
        auto* s = qobject_cast<QSlider*>(target);
        if (!s || s->orientation()!=Qt::Horizontal || s->tickPosition()!=QSlider::NoTicks) return false;
        QStyleOptionSlider opt;
        opt.initFrom(s);
        opt.orientation=Qt::Horizontal;
        opt.minimum=s->minimum();
        opt.maximum=s->maximum();
        opt.sliderPosition=s->sliderPosition();
        opt.sliderValue=s->value();
        opt.upsideDown=s->invertedAppearance() != (s->layoutDirection()==Qt::RightToLeft);
        opt.direction=Qt::LeftToRight;
        const auto handle=s->style()->subControlRect(QStyle::CC_Slider,&opt,QStyle::SC_SliderHandle,s);
        if (handle.isEmpty() || s->width()<handle.width()) return false;
        const qreal x=QRectF(handle).center().x(), y=s->height()/2.;
        const qreal r=std::min({9.,y-1.,handle.width()/2.});
        if (r<3) return false;
        const qreal start=handle.width()/2., end=s->width()-start;
        QPainter p(s);
        p.setRenderHint(QPainter::Antialiasing);
        if (!s->isEnabled()) p.setOpacity(.42);
        p.setPen(QPen(QColor("#515156"),4.,Qt::SolidLine,Qt::RoundCap));
        p.drawLine(QPointF(start,y),QPointF(end,y));
        p.setPen(QPen(QColor(s->isSliderDown()?"#55acff":"#258afa"),4.,Qt::SolidLine,Qt::RoundCap));
        p.drawLine(QPointF(opt.upsideDown ? end : start,y),QPointF(x,y));
        p.setPen(Qt::NoPen);
        if (s->hasFocus() || s->isSliderDown()) {
            p.setBrush(QColor(55,154,255,125));
            p.drawEllipse(QPointF(x,y),r+2,r+2);
        }
        p.setBrush(QColor(0,0,0,70));
        p.drawEllipse(QPointF(x,y+1),r+.5,r+.5);
        QLinearGradient pearl(x,y-r,x,y+r);
        pearl.setColorAt(0,QColor("#ffffff"));
        pearl.setColorAt(1,QColor(s->isSliderDown()?"#dcecff":"#ececf0"));
        p.setBrush(pearl);
        p.drawEllipse(QPointF(x,y),r,r);
        return true;
    }
};

void MainWindow::apply_studio_style() {
    if (!preview_scopes_ || studio_preview_) return;
    studio_preview_ = true;
    qApp->installEventFilter(new StudioSliderPaint(qApp));
    preview_brand_->show();
    setProperty("studioUI",true);
    qApp->setProperty("studioUI",true);
    if (media_panel_) media_panel_->set_studio(true);
    auto* shot = findChild<QWidget*>("previewShotInfo");
    auto* header = findChild<QWidget*>("studioViewerHeader");
    auto* bar = findChild<QWidget*>("toolbar");
    auto* row = static_cast<QHBoxLayout*>(bar->layout());
    header->layout()->addWidget(shot);
    shot->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    header->setVisible(!picture_only_);
    if (auto* h=findChild<QWidget*>("viewerTools")) h->setMinimumHeight(38);
    shot->show();
    row->setSpacing(6);
    tabs_->setFixedHeight(36);
    for (const auto& key : {"rec","deliver","batch"}) {
        auto* b = tabs_->button(key);
        QPixmap glyph(40,40);
        glyph.setDevicePixelRatio(2);
        glyph.fill(Qt::transparent);
        QPainter p(&glyph);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#e3e9f4"),1.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        if (QString(key)=="rec") {
            for (int i=0;i<3;++i) {
                int y=5+5*i,x=i==1?13:7;
                p.drawLine(3,y,x-2,y); p.drawEllipse(QPoint(x,y),2,2); p.drawLine(x+2,y,17,y);
            }
        } else if (QString(key)=="deliver") {
            p.drawLine(10,2,10,12); p.drawLine(6,6,10,2); p.drawLine(14,6,10,2);
            p.drawPolyline(QPolygon({{3,10},{3,17},{17,17},{17,10}}));
        } else {
            for (int y : {5,10,15}) { p.drawPoint(3,y); p.drawLine(7,y,17,y); }
        }
        p.end();
        b->setIcon(QIcon(glyph));
        b->setIconSize(QSize(18,18));
    }
    for (auto* l:findChildren<QLabel*>())
        if (l->property("studioSection").toBool()) l->show();
    wave_->setFixedHeight(115);
    hist_->setFixedHeight(115);
    if (auto* intro=findChild<QLabel*>("reflIntro")) {
        intro->setToolTip(intro->text());
        intro->setText(tr("Draw a mask on the glass. At 100% the picture stays unchanged."));
    }
    qApp->setStyleSheet(qApp->styleSheet() + QStringLiteral(R"QSS(
QSlider::handle:horizontal { width:20px; height:20px; margin:-8px 0; border-radius:10px; }
QWidget#timelineBar QSlider::handle:horizontal, QWidget#mediaZoomRow QSlider::handle:horizontal { width:16px; height:16px; margin:-6px 0; border-radius:8px; }
QPushButton, QToolButton, QSpinBox, QDoubleSpinBox, QLineEdit, QComboBox, QPlainTextEdit { border-radius:7px; }
QCheckBox::indicator, QWidget#recReflectionCard QCheckBox::indicator { border-radius:5px; }
QCheckBox::indicator:checked, QWidget#recReflectionCard QCheckBox::indicator:checked { background:#2486f5; border:1px solid #4596ff; }
QScrollBar:vertical { background:transparent; width:8px; }
QScrollBar::handle:vertical { background:#515156; border-radius:4px; min-height:32px; }
QScrollBar::handle:vertical:hover { background:#77777c; }
QToolTip { background:#303034; color:#f4f4f7; border:1px solid #48484c; padding:5px; }
QMenu { background:#242427; border:1px solid #414145; padding:5px; }
QMenu::item { padding:6px 22px; }
QDialog, QDialogQDialog, QDialog QWidget[role="card"] { background-color:#1c1c1f; }
QDialog QPushButton, QDialog QComboBox, QDialog QLineEdit, QDialog QSpinBox, QMenu { border-radius:7px; }
QDialog QLineEdit, QDialog QSpinBox, QDialog QComboBox { background:#2a2a2e; border:1px solid #414146; padding:4px; }
QDialog QPushButton#exportGo, QDialog QPushButton:default { background:#266bca; color:white; }
QDialog QWidget[role="tile"] { border-radius:10px; }
QDialog QLabel[role="title"] { font-size:19px; font-weight:600; }
QMenu::item:selected { background:#2766aa; border-radius:5px; }
)QSS"));
    auto* plots = static_cast<QBoxLayout*>(scopes_->layout());
    preview_scopes_->layout()->addWidget(scopes_);
    plots->setDirection(QBoxLayout::LeftToRight);
    plots->setSpacing(8);
    for (int i=0;i<plots->count();++i) {
        auto* card = plots->itemAt(i)->widget();
        if (!card) continue;
        plots->setStretch(i,1);
        const int pad=7;
        card->layout()->setContentsMargins(pad,pad,pad,pad);
        card->layout()->setSpacing(5);
        for (auto* l : card->findChildren<QLabel*>())
            if (l->property("role") == "note") {
                l->hide();
                card->setToolTip(l->toolTip().isEmpty() ? l->text() : l->toolTip());
            }
    }
    vector_->setFixedHeight(115);
    parade_->setMinimumHeight(115);
    scopes_->show();
    rail_right_->setFixedWidth(332);
    const auto studioControls = QStringLiteral(R"QSS(
QWidget#toolbar, QWidget#railLeft, QWidget#railRight, QWidget#railColumn, QScrollArea#railscroll { background: #1c1c1e; }
QWidget#toolbar { border-bottom: 1px solid #343436; }
QWidget#railLeft { border-right: 1px solid #343436; }
QWidget#railRight { border-left: 1px solid #343436; }
QLabel#studioName { font-size: 15px; font-weight: 700; color: #fafafa; letter-spacing: 1px; }
QWidget#studioScopes { background: #141414; }
QWidget[role="card"] { background: #222224; border: 1px solid #303033; border-radius: 9px; }
QWidget#scopes QWidget[role="card"] { background: #171719; border: 1px solid #303033; border-radius: 8px; }
QLabel[role="title"] { color: #f4f4f5; font-size: 16px; font-weight: 600; }
QLabel[role="slider-lab"], QLabel[role="key"] { font-size: 13px; color: #eeeeef; }
QLabel[role="slider-val"] { color:#b8d8ff; }
QWidget[role="seg"] { border-radius: 7px; background: #29292c; border: 0; }
QWidget[role="seg"] QPushButton { background: transparent; color: #ceced1; border: none; border-radius: 6px; padding: 3px 7px; }
QWidget[role="seg"] QPushButton:hover { background: #3b3b3e; }
QWidget[role="seg"] QPushButton:checked { background: #316da9; color: white; }
QWidget[role="seg"] QPushButton:disabled { color: #88888c; }
QPushButton#tbRender, QPushButton#inspectorRender { background: #2769b4; border: 1px solid #417dc6; color: white; border-radius: 7px; font-weight: 600; }
QPushButton#tbRender:hover, QPushButton#inspectorRender:hover { background: #327cca; }
QPushButton#tbRender:disabled, QPushButton#inspectorRender:disabled { background: #31343a; border-color:#3a3c42; color:#9499a3; }
QWidget#railColumn QSlider { min-height:24px; }
QWidget#railColumn QSlider::handle:horizontal { width:20px; height:20px; margin:-8px 0; border-radius:10px; }
QWidget#railColumn QSpinBox, QWidget#railColumn QDoubleSpinBox { background:#303034; color:#f1f1f6; border:1px solid #414145; border-radius:7px; }
QWidget#railColumn QPushButton, QWidget#viewerPill QPushButton { border-radius:7px; }
QWidget#viewerPill QPushButton:checked { background:#46464b; color:white; }
QWidget#toolbar QPushButton#tbAuto { background:#343438; border-radius:8px; }
QWidget#toolbar QPushButton#tbRender, QPushButton#inspectorRender { background:#1674d9; border-radius:8px; }
QWidget#toolbar QPushButton#tbRender:disabled, QPushButton#inspectorRender:disabled { background:#343438; color:#929297; }
QComboBox, QLineEdit { border-radius: 6px; background: #2b2b2e; border: 1px solid #404044; }
QWidget#viewerPill { background:#242427; border-radius: 14px; }
QLabel[studioSection="true"] { font-size:13px; color:#ececf2; font-weight:600; padding-top:8px; border-top:1px solid #39393d; }
QWidget#railColumn QPushButton[role="fold"] { text-align:left; background:#2a2a2d; border-radius:7px; padding-left:10px; }
QWidget#studioViewerHeader { background:#19191b; border-bottom:1px solid #2a2a2c; }
QLabel#shotTitle { font-size:14px; font-weight:600; color:#f6f6f9; }
QLabel#shotSub { font-size:11px; color:#aaaab1; }
QWidget#panelsSeg QPushButton { padding:4px 7px; }
QWidget#itabs QPushButton { padding:5px 9px; font-weight:600; }
QWidget#itabs QPushButton:checked { background:#3a3a40; color:#fff; }
QWidget#itabs { background:#151517; border-radius:9px; }
QWidget#transport QLabel#tc { font-size:16px; font-weight:500; color:#f3f4f5; }
QWidget#transport QToolButton#btnPrev, QWidget#transport QToolButton#btnNext { background:#29292e; border-radius:15px; }
QWidget#transport QToolButton#btnPrev:hover, QWidget#transport QToolButton#btnNext:hover { background:#42424b; }
QWidget#transport QPushButton#timelineFit { color:#c1d8f6; background:#29292d; border-radius:6px; }
QWidget#transport { background:#1b1b1e; border-top:1px solid #303035; }
QListWidget#mediaClips::item { border:1px solid #303035; border-radius:10px; background:#212124; }
QListWidget#mediaClips::item:selected { background:#213247; border:1px solid #5495e7; color:white; }
QLineEdit#mediaSearch { padding:6px 9px; border-radius:10px; }
QWidget#batchMain { background:#151517; }
QWidget#batchPanelInner { background:#1c1c1f; }
QWidget#batchMain QTreeWidget, QWidget#batchList { background:#1b1b1d; border:1px solid #303035; border-radius:10px; }
QWidget#batchMain QHeaderView::section { background:#232326; color:#c3c3cb; border:none; padding:7px; }
QLabel#batchTitle { font-size:24px; font-weight:600; }
QToolButton#batchAdd { border-radius:7px; background:#286cc1; color:white; }
QWidget#batchPanel QPushButton, QWidget#railRight QPushButton[role="minor"] { border-radius:6px; }
)QSS");
    centralWidget()->setStyleSheet(studioControls);
    // Tool windows live outside centralWidget. Share the inspector controls,
    // then style only the floating surfaces and their chrome.
    const auto floating = studioControls + QStringLiteral(R"QSS(
QWidget#floatCard, QWidget#railCard { background:rgba(32,32,35,238); border:1px solid rgba(255,255,255,38); border-radius:16px; }
QWidget#floatCard QWidget[floating="true"] { background:transparent; border:none; }
QWidget#floatCard QLabel#floatTitle { color:#f5f5f7; font-size:14px; font-weight:600; }
QWidget#floatCard QPushButton#floatClose { background:#444448; color:#dedee3; border:none; padding:0; min-width:22px; min-height:22px; border-radius:10px; font-size:16px; }
QWidget#floatCard QPushButton#floatClose:hover { background:#616167; color:white; }
QWidget#floatCard QSlider { min-height:24px; }
QWidget#floatCard QSlider::handle:horizontal { width:20px; height:20px; margin:-8px 0; border-radius:10px; }
QWidget#floatCard QLineEdit#floatPrompt { background:#353539; border:1px solid #48484e; padding:6px 10px; border-radius:9px; }
QWidget#floatCard QPushButton#floatPromptPreview { color:white; background:#1674d9; padding:7px 14px; border:none; border-radius:9px; }
QWidget#floatCard QPushButton#floatPromptPreview:hover { background:#2685ef; }
QWidget#floatCard QPushButton[role="fold"] { text-align:left; background:#343438; border-radius:7px; padding-left:10px; }
QWidget#railCard QPushButton { min-width:36px; max-width:36px; min-height:36px; max-height:36px; padding:0px; border-radius:10px; }
QWidget#railCard QPushButton:checked { background:#316da9; border:none; border-radius:10px; }
)QSS");
    if (widget_rail_) {
        widget_rail_->setProperty("studioUI", true);
        widget_rail_->setStyleSheet(floating);
    }
    for (auto& entry : floats_) if (auto* panel = entry.second.win) {
        panel->setProperty("studioUI", true);
        panel->setStyleSheet(floating);
    }
    sync_ui();
}

void MainWindow::sync_preview_inspector() {
    if (!preview_tools_) return;
    const bool grouped = studio_preview_ && workspace_ != "simple";
    if (auto* header=findChild<QWidget*>("studioViewerHeader")) header->setVisible(studio_preview_ && !picture_only_);
    if (auto* stages=dynamic_cast<Seg*>(rail_right_->findChild<QWidget*>("studioDelivery"))) {
        stages->setVisible(grouped);
        const auto stage=stages->on();
        for (auto id : {"studioFormats","studioOptions","studioDestination"}) {
            auto* group=rail_right_->findChild<QWidget*>(id);
            const QString name(id);
            if (group) group->setVisible(!grouped || (name=="studioFormats" ? stage=="format" :
                name=="studioOptions" ? stage=="options" : stage=="destination"));
        }
        if (stages->property("previousStage").toString()!=stage) {
            stages->setProperty("previousStage",stage);
            if (auto* area=rail_right_->findChild<QScrollArea*>("railscroll")) area->verticalScrollBar()->setValue(0);
        }
    }
    preview_tools_->setVisible(grouped);
    auto* col = preview_tools_->parentWidget();
    const auto selected = preview_tools_->on();
    if (region_pick_armed_ && grouped && selected!="light") arm_region_pick(false);
    const auto section = [&](const char* id, const char* group) {
        if (auto* w=col->findChild<QWidget*>(id))
            w->setVisible(grouped ? selected==group : (workspace_!="simple" || QString(group)!="source"));
    };
    section("recSourceTitle","source");
    section("recSourceCard","source");
    if (auto* group=col->findChild<QWidget*>("recCalibrationGroup"))
        group->setVisible(!grouped || selected=="source");
    if (auto* group=col->findChild<QWidget*>("recRegionEvGroup"))
        group->setVisible(!grouped || selected=="light");
    section("recHealthTitle","repair");
    section("recHealthCard","repair");
    section("recReconTitle","light");
    section("recReconCard","light");
    section("recHighlightsTitle","light");
    section("recHighlightsCard","light");
    section("recReflectionTitle","glass");
    section("recReflectionCard","glass");
    if (auto* ai = rail_right_->findChild<QWidget*>("reconAiCard"))
        ai->setVisible(grouped ? selected=="repair" || selected=="glass" : workspace_!="simple");
    if (auto* l=col->findChild<QLabel*>("recReconTitle"); l) l->setText(grouped ? tr("Light") : tr("Reconstruction"));
    if (auto* area=rail_right_->findChild<QScrollArea*>("railscroll")) {
        if (area->property("selectedGroup").toString()!=selected) {
            area->setProperty("selectedGroup",selected);
            area->verticalScrollBar()->setValue(0);
        }
    }
}
