#include <QStyledItemDelegate>
#include "media_library.hpp"

#include <QApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QRegularExpression>
#include <QMouseEvent>
#include <QFormLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QProgressBar>
#include <QTreeWidget>
#include <QScrollArea>
#include <QStandardPaths>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <cmath>
#include <optional>

#include "rudra/media/sequence.hpp"
#include "theme.hpp"
#include "widgets.hpp"

namespace rudra::app {
namespace {

bool listed(const std::vector<std::string>& suffixes, const QString& path) {
    const std::string s = QFileInfo(path).suffix().toLower().prepend('.').toStdString();
    return std::find(suffixes.begin(), suffixes.end(), s) != suffixes.end();
}

// The theme's hues (ui/theme.css): gold for clipped, the accent for crushed, ok for delivered.
QColor smart_dot(const char* key) {
    return theme_colour(QString(key) == MediaLibrary::kClipped      ? QStringLiteral("gold")
                        : QString(key) == MediaLibrary::kCrushed    ? QStringLiteral("accent")
                        : QString(key) == MediaLibrary::kDeadPixels ? QStringLiteral("bad")
                                                                    : QStringLiteral("ok"));
}

QString thumb_dir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/thumbs");
}

QString thumb_file(const QString& path) {
    return thumb_dir() + QLatin1Char('/') +
           QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex()) +
           QStringLiteral(".png");
}

}  // namespace

// ---- MediaClip / MediaLibrary ---------------------------------------------------------------

QString MediaClip::name() const { return label.isEmpty() ? file_name() : label; }

QString MediaClip::file_name() const { return QFileInfo(path).fileName(); }

bool MediaClip::offline() const { return !QFileInfo::exists(path); }

QString MediaClip::meta_text(const char* key) const {
    const QJsonValue v = meta.value(QLatin1String(key));
    if (v.isString()) return v.toString();
    if (v.isDouble()) {
        const double d = v.toDouble();
        return d == std::floor(d) ? QString::number(qint64(d)) : QString::number(d, 'f', 3).remove(QRegularExpression(QStringLiteral("0+$")));
    }
    return {};
}

const std::vector<ClipColour>& clip_colours() {
    static const std::vector<ClipColour> c = {
        {"red", "Red", qRgb(0xe5, 0x48, 0x4d)},      {"orange", "Orange", qRgb(0xf0, 0x8c, 0x3a)},
        {"yellow", "Yellow", qRgb(0xe8, 0xc5, 0x47)}, {"green", "Green", qRgb(0x4c, 0xb8, 0x6b)},
        {"teal", "Teal", qRgb(0x3a, 0xb7, 0xb0)},     {"blue", "Blue", qRgb(0x40, 0x8c, 0xf0)},
        {"purple", "Purple", qRgb(0x9b, 0x6b, 0xe0)}, {"pink", "Pink", qRgb(0xe0, 0x6b, 0xb4)}};
    return c;
}

QColor clip_colour(const QString& key) {
    for (const auto& c : clip_colours())
        if (key == QLatin1String(c.key)) return QColor(c.rgb);
    return {};
}

QJsonObject MediaClip::settings() const {
    return has_settings() ? versions.at(version).toObject().value("settings").toObject() : QJsonObject();
}

void MediaClip::set_settings(const QJsonObject& s) {
    if (!has_settings()) {
        add_version(s);
        return;
    }
    QJsonObject v = versions.at(version).toObject();
    v["settings"] = s;
    versions.replace(version, v);
}

int MediaClip::add_version(const QJsonObject& s) {
    versions.append(QJsonObject{{"name", QStringLiteral("v%1").arg(versions.size() + 1)}, {"settings", s}});
    version = int(versions.size()) - 1;
    return version;
}

QString MediaClip::version_name() const {
    return has_settings() ? versions.at(version).toObject().value("name").toString() : QString();
}

QString MediaClip::badge() const {
    const QString ext = QFileInfo(path).suffix().toUpper();
    if (kind == "folder") return QStringLiteral("SEQ");
    if (ext == "JPEG") return QStringLiteral("JPG");
    if (ext == "TIFF") return QStringLiteral("TIF");
    return ext.left(4);
}

QString MediaLibrary::clean(const QString& path) { return QDir::cleanPath(QFileInfo(path).absoluteFilePath()); }

QString MediaLibrary::kind_of(const QString& path) {
    const QFileInfo fi(path);
    if (fi.isDir()) return QStringLiteral("folder");
    if (listed(video_suffixes(), path)) return QStringLiteral("movie");
    return QStringLiteral("still");
}

MediaClip* MediaLibrary::add(const QString& path) {
    if (path.isEmpty() || QFileInfo(path).suffix().compare(QStringLiteral("rudra"), Qt::CaseInsensitive) == 0) return nullptr;
    const QString p = clean(path);
    if (MediaClip* c = find(p)) return c;
    MediaClip c;
    c.path = p;
    c.kind = kind_of(p);
    clips_.insert(clips_.begin(), c);   // the newest first
    return &clips_.front();
}

MediaClip* MediaLibrary::find(const QString& path) {
    const QString p = clean(path);
    for (auto& c : clips_)
        if (c.path == p) return &c;
    return nullptr;
}

const MediaClip* MediaLibrary::find(const QString& path) const { return const_cast<MediaLibrary*>(this)->find(path); }

bool MediaLibrary::remove(const QString& path) {
    const QString p = clean(path);
    const auto it = std::find_if(clips_.begin(), clips_.end(), [&](const MediaClip& c) { return c.path == p; });
    if (it == clips_.end()) return false;
    clips_.erase(it);
    return true;
}

QString MediaLibrary::bin_leaf(const QString& bin) { return bin.section(QLatin1Char('/'), -1); }

QString MediaLibrary::bin_parent(const QString& bin) {
    const qsizetype i = bin.lastIndexOf(QLatin1Char('/'));
    return i < 0 ? QString() : bin.left(i);
}

QString MediaLibrary::create_bin(const QString& wanted, const QString& parent) {
    QString base = wanted.trimmed().isEmpty() ? QStringLiteral("Bin") : wanted.trimmed();
    base.replace(QLatin1Char('/'), QLatin1Char('-'));
    const QString prefix = !parent.isEmpty() && bins_.contains(parent) ? parent + QLatin1Char('/') : QString();
    QString name = prefix + base;
    for (int i = 2; bins_.contains(name, Qt::CaseInsensitive) || name == kAll || name.startsWith("smart:"); ++i)
        name = prefix + base + QStringLiteral(" %1").arg(i);
    bins_ << name;
    return name;
}

bool MediaLibrary::rename_bin(const QString& from, const QString& to) {
    QString t = to.trimmed();
    if (!t.contains(QLatin1Char('/')) && !bin_parent(from).isEmpty()) t = bin_parent(from) + QLatin1Char('/') + t;
    return rename_full(from, t);
}

bool MediaLibrary::rename_full(const QString& from, const QString& t) {
    if (!bins_.contains(from) || t.isEmpty()) return false;
    if (t != from && bins_.contains(t, Qt::CaseInsensitive)) return false;
    if (t.startsWith(from + QLatin1Char('/'))) return false;   // not inside itself
    // The bin and every bin inside it, and the clips filed in them.
    auto renamed = [&](const QString& b) -> QString {
        if (b == from) return t;
        if (b.startsWith(from + QLatin1Char('/'))) return t + b.mid(from.size());
        return b;
    };
    for (QString& b : bins_) b = renamed(b);
    for (auto& c : clips_)
        for (auto& b : c.bins) b = renamed(b);
    return true;
}

bool MediaLibrary::delete_bin(const QString& name) {
    if (!bins_.contains(name)) return false;
    auto gone = [&](const QString& b) { return b == name || b.startsWith(name + QLatin1Char('/')); };
    bins_.removeIf(gone);
    for (auto& c : clips_) c.bins.removeIf(gone);
    return true;
}

bool MediaLibrary::move_bin(const QString& bin, const QString& into) {
    if (!bins_.contains(bin) || (!into.isEmpty() && !bins_.contains(into))) return false;
    if (into == bin || into.startsWith(bin + QLatin1Char('/')) || bin_parent(bin) == into) return false;
    return rename_full(bin, (into.isEmpty() ? QString() : into + QLatin1Char('/')) + bin_leaf(bin));
}

QStringList MediaLibrary::bins_in_order() const {
    QStringList out = bins_;
    // By path, a parent before its children: compare segment by segment.
    std::sort(out.begin(), out.end(), [](const QString& a, const QString& b) {
        const QStringList x = a.split(QLatin1Char('/')), y = b.split(QLatin1Char('/'));
        for (qsizetype i = 0; i < std::min(x.size(), y.size()); ++i)
            if (const int c = QString::compare(x[i], y[i], Qt::CaseInsensitive); c != 0) return c < 0;
        return x.size() < y.size();
    });
    return out;
}

bool MediaLibrary::relink(const QString& from, const QString& to) {
    MediaClip* c = find(from);
    const QString t = clean(to);
    if (!c || t.isEmpty() || !QFileInfo::exists(t) || (find(t) && find(t) != c)) return false;
    c->path = t;
    c->kind = kind_of(t);
    c->clipped_pct = c->crushed_pct = -1.0;   // looked at again where it is now
    c->meta = {};
    return true;
}

bool MediaLibrary::file(const QString& path, const QString& bin) {
    MediaClip* c = find(path);
    if (!c || !bins_.contains(bin) || c->bins.contains(bin)) return false;
    c->bins << bin;
    return true;
}

bool MediaLibrary::unfile(const QString& path, const QString& bin) {
    MediaClip* c = find(path);
    return c && c->bins.removeAll(bin) > 0;
}

std::vector<const MediaClip*> MediaLibrary::in(const QString& bin, const QString& search) const {
    std::vector<const MediaClip*> out;
    for (const auto& c : clips_) {
        const bool member = bin == kAll || (bin == kClipped && c.clipped) || (bin == kCrushed && c.crushed) ||
                            (bin == kDelivered && c.delivered) || (bin == kDeadPixels && c.dead_pixels) || c.bins.contains(bin);
        if (member && (search.isEmpty() || c.name().contains(search, Qt::CaseInsensitive) ||
                       c.file_name().contains(search, Qt::CaseInsensitive) || c.meta_text("reel").contains(search, Qt::CaseInsensitive)))
            out.push_back(&c);
    }
    return out;
}

QJsonObject MediaLibrary::to_json() const {
    QJsonArray clips;
    for (const auto& c : clips_) {
        QJsonObject o{{"path", c.path}, {"kind", c.kind}};
        if (!c.bins.isEmpty()) o["bins"] = QJsonArray::fromStringList(c.bins);
        if (c.clipped) o["clipped"] = true;
        if (c.crushed) o["crushed"] = true;
        if (c.dead_pixels) o["dead_pixels"] = true;
        if (c.delivered) o["delivered"] = true;
        if (!c.info.isEmpty()) o["info"] = c.info;
        if (!c.length.isEmpty()) o["length"] = c.length;
        if (!c.meta.isEmpty()) o["meta"] = c.meta;
        if (!c.label.isEmpty()) o["label"] = c.label;
        if (!c.colour.isEmpty()) o["colour"] = c.colour;
        if (!c.flag.isEmpty()) o["flag"] = c.flag;
        if (c.scanned()) {
            o["clipped_pct"] = c.clipped_pct;
            o["crushed_pct"] = c.crushed_pct;
        }
        if (c.has_settings()) {
            o["versions"] = c.versions;
            o["version"] = c.version;
        }
        clips.append(o);
    }
    return QJsonObject{{"bins", QJsonArray::fromStringList(bins_)}, {"clips", clips}};
}

void MediaLibrary::from_json(const QJsonObject& j) {
    clear();
    for (const auto& b : j.value("bins").toArray())
        if (const QString n = b.toString().trimmed(); !n.isEmpty() && !bins_.contains(n)) bins_ << n;
    for (const auto& v : j.value("clips").toArray()) {
        const QJsonObject o = v.toObject();
        const QString p = o.value("path").toString();
        if (p.isEmpty() || find(p)) continue;
        MediaClip c;
        c.path = clean(p);
        c.kind = o.value("kind").toString(kind_of(p));
        for (const auto& b : o.value("bins").toArray())
            if (bins_.contains(b.toString())) c.bins << b.toString();
        c.clipped = o.value("clipped").toBool();
        c.crushed = o.value("crushed").toBool();
        c.dead_pixels = o.value("dead_pixels").toBool();
        c.delivered = o.value("delivered").toBool();
        c.info = o.value("info").toString();
        c.length = o.value("length").toString();
        c.meta = o.value("meta").toObject();
        c.label = o.value("label").toString();
        c.colour = o.value("colour").toString();
        c.flag = o.value("flag").toString();
        c.clipped_pct = o.value("clipped_pct").toDouble(-1.0);
        c.crushed_pct = o.value("crushed_pct").toDouble(-1.0);
        c.versions = o.value("versions").toArray();
        c.version = c.versions.isEmpty() ? -1 : std::clamp(o.value("version").toInt(0), 0, int(c.versions.size()) - 1);
        clips_.push_back(c);
    }
}

void MediaLibrary::clear() {
    clips_.clear();
    bins_.clear();
}

// ---- ClipList ----------------------------------------------------------------------------------

class StudioClipDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void initStyleOption(QStyleOptionViewItem* opt, const QModelIndex& index) const override {
        QStyledItemDelegate::initStyleOption(opt,index);
        if (parent()->property("poster").toBool()) {
            opt->decorationPosition = QStyleOptionViewItem::Top;
            opt->decorationAlignment = Qt::AlignCenter;
            opt->displayAlignment = Qt::AlignCenter;
        }
    }
};

ClipList::ClipList(QWidget* parent) : QListWidget(parent) {
    setObjectName("mediaClips");
    setItemDelegate(new StudioClipDelegate(this));
    setDragEnabled(true);
    setDragDropMode(QAbstractItemView::DragOnly);
    setDefaultDropAction(Qt::CopyAction);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setMovement(QListView::Static);
    setResizeMode(QListView::Adjust);
    setUniformItemSizes(true);
    setWordWrap(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
}

void ClipList::startDrag(Qt::DropActions actions) {
    QStringList paths;
    for (auto* it : selectedItems()) paths << it->data(Qt::UserRole).toString();
    if (dragging) dragging(paths);
    QListWidget::startDrag(actions);   // returns when the drop is done
    if (dragging) dragging({});
}

void ClipList::resizeEvent(QResizeEvent* e) {
    QListWidget::resizeEvent(e);
    fit_grid();
}

void ClipList::set_card_width(int w) {
    card_ = std::clamp(w, 80, 240);
    fit_grid();
}

// 1.5: an empty bin is a drop target that says so, as an NLE's empty bin does.
void ClipList::paintEvent(QPaintEvent* e) {
    QListWidget::paintEvent(e);
    if (count() > 0 || empty_text.isEmpty()) return;
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(viewport()->rect()).adjusted(6, 6, -6, -6);
    const QRectF box(r.left(), r.top(), r.width(), std::min(r.height(), 150.0));
    QPen pen(theme_colour(QStringLiteral("line-2")), 1.2, Qt::DashLine);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(box, 8, 8);
    QFont f = font();
    f.setPixelSize(12);
    p.setFont(f);
    p.setPen(theme_colour(QStringLiteral("ink-3")));
    p.drawText(box.adjusted(12, 8, -12, -8), Qt::AlignCenter | Qt::TextWordWrap, empty_text);
}

void ClipList::mouseDoubleClickEvent(QMouseEvent* e) {
    if (!itemAt(e->position().toPoint()) && empty_double_clicked) {
        empty_double_clicked();
        return;
    }
    QListWidget::mouseDoubleClickEvent(e);
}

void ClipList::fit_grid() {
    if (viewMode() != QListView::IconMode) return;
    // Two to a row at the rail's width (240 px and up); one more for every 130 px past it.
    // The width with the scroll bar's room taken off always: when the bar comes, the cells still fit.
    const int w = std::max(80, width() - 2 * frameWidth() - style()->pixelMetric(QStyle::PM_ScrollBarExtent) - 2);
    const int cols = std::max(1, w / card_);
    const int cell = w / cols;
    const QSize icon(cell - 10, int((cell - 10) * 0.56));
    if (iconSize() != icon) setIconSize(icon);
    const QSize grid(cell, icon.height() + 40);
    if (gridSize() != grid) {
        setGridSize(grid);
        for (int i = 0; i < count(); ++i) item(i)->setSizeHint(grid);
    }
}

QStringList ClipList::mimeTypes() const { return {QString::fromLatin1(kMime), QStringLiteral("text/uri-list")}; }

QMimeData* ClipList::mimeData(const QList<QListWidgetItem*>& items) const {
    auto* m = new QMimeData;
    QList<QUrl> urls;
    QStringList paths;
    for (auto* it : items) {
        const QString p = it->data(Qt::UserRole).toString();
        paths << p;
        urls << QUrl::fromLocalFile(p);
    }
    m->setData(QString::fromLatin1(kMime), paths.join(QLatin1Char('\n')).toUtf8());
    m->setUrls(urls);   // and as files: another app, or the window's own drop, takes them too
    return m;
}

// ---- ClipTable (1.5) ---------------------------------------------------------------------------

namespace {

// A row sorts by its column's key (UserRole + 1) when it has one: durations by seconds, sizes by pixels.
class ClipRow : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& o) const override {
        const int c = treeWidget() ? treeWidget()->sortColumn() : 0;
        const QVariant a = data(c, Qt::UserRole + 1), b = o.data(c, Qt::UserRole + 1);
        if (a.isValid() && b.isValid()) {
            if (a.typeId() == QMetaType::QString) return QString::localeAwareCompare(a.toString(), b.toString()) < 0;
            return a.toDouble() < b.toDouble();
        }
        return QString::localeAwareCompare(text(c), o.text(c)) < 0;
    }
};

QString fps_text(double fps) {
    if (fps <= 0) return {};
    QString t = QString::number(fps, 'f', 3);
    while (t.endsWith('0')) t.chop(1);
    if (t.endsWith('.')) t.chop(1);
    return t;
}

QString pretty_tag(QString t) {
    static const std::map<QString, QString> m = {{"bt709", "Rec.709"},      {"bt2020", "Rec.2020"},       {"bt2020nc", "Rec.2020 NCL"},
                                                 {"smpte2084", "PQ"},       {"arib-std-b67", "HLG"},      {"iec61966-2-1", "sRGB"},
                                                 {"smpte170m", "Rec.601"},  {"bt470bg", "Rec.601 PAL"}, {"tv", "Limited"},
                                                 {"pc", "Full"},            {"smpte432", "P3-D65"},       {"smpte431", "DCI-P3"},
                                                 {"progressive", "Progressive"}};
    const auto it = m.find(t);
    return it == m.end() ? t : it->second;
}

}  // namespace

const std::vector<ClipTable::Column>& ClipTable::columns() {
    static const std::vector<Column> c = {
        {"name", "Name", true},          {"type", "Type", true},         {"duration", "Duration", true},
        {"frames", "Frames", false},     {"fps", "FPS", true},           {"resolution", "Resolution", true},
        {"codec", "Codec", true},        {"bits", "Bit depth", false},   {"colour_space", "Colour", false},
        {"timecode", "Start TC", true},  {"reel", "Reel", false},        {"label", "Clip colour", false},
        {"flag", "Flag", false},         {"path", "Path", false}};
    return c;
}

ClipTable::ClipTable(QWidget* parent) : QTreeWidget(parent) {
    setObjectName("mediaTable");
    setRootIsDecorated(false);
    setUniformRowHeights(true);
    setAlternatingRowColors(true);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setDragEnabled(true);
    setDragDropMode(QAbstractItemView::DragOnly);
    setDefaultDropAction(Qt::CopyAction);
    setFrameShape(QFrame::NoFrame);
    setIconSize(QSize(40, 23));
    setColumnCount(int(columns().size()));
    QStringList titles;
    for (const auto& c : columns()) titles << QString::fromLatin1(c.title);
    setHeaderLabels(titles);
    header()->setStretchLastSection(false);
    header()->setSectionsMovable(true);
    header()->setContextMenuPolicy(Qt::CustomContextMenu);
    header()->setDefaultSectionSize(90);
    header()->setMinimumSectionSize(36);
    // Widths for what each column holds; the last one shown is never cut by the panel's edge (scroll instead).
    const std::map<std::string, int> widths = {{"name", 160}, {"type", 96}, {"duration", 66}, {"frames", 60}, {"fps", 52},
                                               {"resolution", 96}, {"codec", 120}, {"bits", 110}, {"colour_space", 120},
                                               {"timecode", 92}, {"reel", 90}, {"label", 90}, {"flag", 70}, {"path", 260}};
    for (int i = 0; i < int(columns().size()); ++i)
        if (const auto it = widths.find(columns()[std::size_t(i)].key); it != widths.end()) header()->resizeSection(i, it->second);
    setSortingEnabled(true);
    sortByColumn(-1, Qt::AscendingOrder);   // the panel's own order until a header is clicked
    connect(header(), &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QMenu m(this);
        for (int i = 1; i < int(columns().size()); ++i) {   // Name always shows
            QAction* a = m.addAction(QString::fromLatin1(columns()[std::size_t(i)].title));
            a->setCheckable(true);
            a->setChecked(!isColumnHidden(i));
            connect(a, &QAction::toggled, this, [this, i](bool on) {
                setColumnHidden(i, !on);
                QStringList shown;
                for (int k = 0; k < int(columns().size()); ++k)
                    if (!isColumnHidden(k)) shown << QString::fromLatin1(columns()[std::size_t(k)].key);
                QSettings().setValue(QStringLiteral("media/columns"), shown);
            });
        }
        m.addSeparator();
        m.addAction(QStringLiteral("Default columns"), this, [this] {
            QSettings().remove(QStringLiteral("media/columns"));
            restore_columns();
        });
        m.exec(header()->mapToGlobal(at));
    });
    restore_columns();
}

void ClipTable::restore_columns() {
    const QStringList shown = QSettings().value(QStringLiteral("media/columns")).toStringList();
    for (int i = 0; i < int(columns().size()); ++i) {
        const auto& c = columns()[std::size_t(i)];
        setColumnHidden(i, i != 0 && (shown.isEmpty() ? !c.shown : !shown.contains(QString::fromLatin1(c.key))));
    }
}

int ClipTable::column(const char* key) const {
    for (int i = 0; i < int(columns().size()); ++i)
        if (qstrcmp(columns()[std::size_t(i)].key, key) == 0) return i;
    return -1;
}

QStringList ClipTable::mimeTypes() const { return {QString::fromLatin1(ClipList::kMime), QStringLiteral("text/uri-list")}; }

QMimeData* ClipTable::mimeData(const QList<QTreeWidgetItem*>& items) const {
    auto* m = new QMimeData;
    QList<QUrl> urls;
    QStringList paths;
    for (auto* it : items) {
        const QString p = it->data(0, Qt::UserRole).toString();
        paths << p;
        urls << QUrl::fromLocalFile(p);
    }
    m->setData(QString::fromLatin1(ClipList::kMime), paths.join(QLatin1Char('\n')).toUtf8());
    m->setUrls(urls);
    return m;
}

void ClipTable::startDrag(Qt::DropActions actions) {
    QStringList paths;
    for (auto* it : selectedItems()) paths << it->data(0, Qt::UserRole).toString();
    if (dragging) dragging(paths);
    QTreeWidget::startDrag(actions);
    if (dragging) dragging({});
}

// ---- MediaPanel --------------------------------------------------------------------------------

MediaPanel::MediaPanel(MediaLibrary* library, QWidget* parent) : QWidget(parent), lib_(library) {
    setObjectName("mediaPanel");
    setAcceptDrops(true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);

    auto* head = new QWidget(this);
    head_ = head;
    head->setObjectName("mediaHead");
    auto* hh = new QHBoxLayout(head);
    hh->setContentsMargins(4, 0, 4, 0);
    hh->setSpacing(4);
    auto* title = new QLabel(QStringLiteral("Media"), head);
    title->setProperty("role", "media-title");
    hh->addWidget(title, 1);
    auto tool = [head, hh](const char* id, const QString& text, const QString& tip, bool checkable) {
        auto* b = new QPushButton(text, head);
        b->setObjectName(QString::fromLatin1(id));
        b->setToolTip(tip);
        b->setCheckable(checkable);
        b->setProperty("role", "media-tool");
        b->setFixedSize(26, 26);
        b->setFocusPolicy(Qt::NoFocus);
        hh->addWidget(b);
        return b;
    };
    // 1.5 (Ahmed, 3-4 Dec): one Import, straight to the file picker: videos, images and numbered image sequences
    // (one clip each, when Detect image sequences is on). No separate "folder of frames" import.
    auto* add = new QPushButton(QStringLiteral("+  Import"), head);
    add->setObjectName("mediaImport");
    add->setProperty("role", "media-import");
    add->setToolTip(QStringLiteral("Import videos, images or image sequences (Ctrl+I). Or drop files on the panel"));
    add->setFixedHeight(26);
    add->setMinimumWidth(add->fontMetrics().horizontalAdvance(add->text()) + 26);
    add->setFocusPolicy(Qt::NoFocus);
    add->setCursor(Qt::PointingHandCursor);
    connect(add, &QPushButton::clicked, this, [this] {
        if (import_media) import_media();
        else if (import_files) import_files();
    });
    hh->addWidget(add);
    hh->addSpacing(4);
    grid_btn_ = tool("mediaGrid", QStringLiteral("▦"), QStringLiteral("Thumbnails (hover a clip to scrub through it)"), true);
    list_btn_ = tool("mediaList", QStringLiteral("☰"), QStringLiteral("List: a column for each fact (right-click the header for more)"), true);
    connect(grid_btn_, &QPushButton::clicked, this, [this] { set_list_mode(false); });
    connect(list_btn_, &QPushButton::clicked, this, [this] { set_list_mode(true); });
    auto* more = tool("mediaMore", QStringLiteral("…"), QStringLiteral("Sort, image sequences, relink, clip info"), false);
    connect(more, &QPushButton::clicked, this, [this, more] { panel_menu(more->mapToGlobal(QPoint(0, more->height()))); });
    v->addWidget(head);

    // 1.5: the import's progress while the new clips are looked at (thumbnail, hover frames, metadata, smart bins).
    progress_row_ = new QWidget(this);
    progress_row_->setObjectName("mediaProgress");
    {
        auto* ph = new QHBoxLayout(progress_row_);
        ph->setContentsMargins(4, 0, 4, 0);
        ph->setSpacing(8);
        progress_text_ = new QLabel(progress_row_);
        progress_text_->setObjectName("mediaProgressText");
        progress_text_->setProperty("role", "note");
        progress_bar_ = new QProgressBar(progress_row_);
        progress_bar_->setObjectName("mediaProgressBar");
        progress_bar_->setTextVisible(false);
        progress_bar_->setFixedHeight(4);
        ph->addWidget(progress_text_);
        ph->addWidget(progress_bar_, 1);
    }
    progress_row_->hide();
    v->addWidget(progress_row_);

    search_ = new QLineEdit(this);
    search_->setObjectName("mediaSearch");
    search_->setPlaceholderText(QStringLiteral("Search names and reels"));
    search_->setClearButtonEnabled(true);
    connect(search_, &QLineEdit::textChanged, this, [this] { refresh(); });
    v->addWidget(search_);

    // 1.5: what kind of clip to show, as a bin's filter: everything, videos, images, image sequences.
    kind_seg_ = new Seg(QStringLiteral("mediaKind"),
                        {{QStringLiteral("all"), QStringLiteral("All")},
                         {QStringLiteral("movie"), QStringLiteral("Video")},
                         {QStringLiteral("still"), QStringLiteral("Image")},
                         {QStringLiteral("folder"), QStringLiteral("Sequence")}},
                        this);
    kind_seg_->set_on(kind_);
    kind_seg_->clicked = [this](const QString& k) { show_kind(k); };
    v->addWidget(kind_seg_);

    bins_box_ = new QWidget(this);
    bins_box_->setObjectName("mediaBins");
    bins_v_ = new QVBoxLayout(bins_box_);
    bins_v_->setContentsMargins(0, 0, 0, 0);
    bins_v_->setSpacing(1);
    v->addWidget(bins_box_);

    // 1.5 final: the sidebar's CLIPS heading, with Import (+) and the panel's menu (⋯) beside it.
    clips_head_ = new QWidget(this);
    clips_head_->setObjectName("mediaClipsHead");
    {
        auto* ch = new QHBoxLayout(clips_head_);
        ch->setContentsMargins(6, 10, 2, 2);
        ch->setSpacing(2);
        auto* t = new QLabel(QStringLiteral("CLIPS"), clips_head_);
        t->setObjectName("mediaClipsTitle");
        t->setProperty("role", "media-section");
        ch->addWidget(t, 1);
        auto small = [this, ch](const char* id, const QString& text, const QString& tip) {
            auto* b = new QPushButton(text, clips_head_);
            b->setObjectName(QString::fromLatin1(id));
            b->setProperty("role", "media-add");
            b->setToolTip(tip);
            b->setFixedSize(22, 20);
            b->setFocusPolicy(Qt::NoFocus);
            b->setCursor(Qt::PointingHandCursor);
            ch->addWidget(b);
            return b;
        };
        auto* plus = small("mediaClipsImport", QStringLiteral("+"), QStringLiteral("Import videos, images or image sequences (Ctrl+I)"));
        connect(plus, &QPushButton::clicked, this, [this] {
            if (import_media) import_media();
            else if (import_files) import_files();
        });
        auto* more = small("mediaClipsMore", QStringLiteral("…"), QStringLiteral("Search, sort, show as a list, relink, clip info"));
        connect(more, &QPushButton::clicked, this, [this, more] { panel_menu(more->mapToGlobal(QPoint(0, more->height()))); });
    }
    clips_head_->hide();
    v->addWidget(clips_head_);

    auto* ih = new QWidget(this);
    bin_head_ = ih;
    auto* ihh = new QHBoxLayout(ih);
    ihh->setContentsMargins(4, 6, 4, 0);
    bin_title_ = new QLabel(this);
    bin_title_->setObjectName("mediaBinTitle");
    bin_title_->setProperty("role", "media-bin-title");
    bin_count_ = new QLabel(this);
    bin_count_->setObjectName("mediaBinCount");
    bin_count_->setProperty("role", "note");
    ihh->addWidget(bin_title_, 1);
    ihh->addWidget(bin_count_);
    v->addWidget(ih);

    list_view_ = new ClipList(this);
    list_view_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_view_->empty_text = QStringLiteral("Drop videos, images or image sequences here\n\nor double-click to import");
    list_view_->empty_double_clicked = [this] {
        if (import_media) import_media();
        else if (import_files) import_files();
    };
    list_view_->setMouseTracking(true);
    list_view_->viewport()->setMouseTracking(true);
    list_view_->viewport()->installEventFilter(this);
    list_view_->installEventFilter(this);
    connect(list_view_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QListWidgetItem* it = list_view_->itemAt(at);
        const QPoint g = list_view_->viewport()->mapToGlobal(at);
        if (!it) return panel_menu(g);
        if (!it->isSelected()) {   // a right click on a clip outside the selection: that clip alone
            list_view_->clearSelection();
            it->setSelected(true);
        }
        clip_menu(selected(), g);
    });
    connect(list_view_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        if (open) open({it->data(Qt::UserRole).toString()});
    });
    connect(list_view_, &QListWidget::itemSelectionChanged, this, [this] { update_inspector(); });
    v->addWidget(list_view_, 1);

    table_ = new ClipTable(this);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    table_->installEventFilter(this);
    table_->hide();
    connect(table_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QTreeWidgetItem* it = table_->itemAt(at);
        const QPoint g = table_->viewport()->mapToGlobal(at);
        if (!it) return panel_menu(g);
        if (!it->isSelected()) {
            table_->clearSelection();
            it->setSelected(true);
        }
        clip_menu(selected(), g);
    });
    connect(table_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int) {
        if (open) open({it->data(0, Qt::UserRole).toString()});
    });
    connect(table_, &QTreeWidget::itemSelectionChanged, this, [this] { update_inspector(); });
    v->addWidget(table_, 1);

    // 1.5: Clip info, a docked inspector for the selected clip (or the one on screen), folded by default.
    info_btn_ = new QPushButton(QStringLiteral("Clip info ▸"), this);
    info_btn_->setObjectName("mediaInfoBtn");
    info_btn_->setProperty("role", "media-fold");
    info_btn_->setFlat(true);
    info_btn_->setFocusPolicy(Qt::NoFocus);
    info_btn_->setCursor(Qt::PointingHandCursor);
    info_btn_->setToolTip(QStringLiteral("Everything RUDRA knows about the selected clip"));
    connect(info_btn_, &QPushButton::clicked, this, [this] { show_info(info_box_->isHidden()); });
    v->addWidget(info_btn_);
    info_box_ = new QWidget(this);
    info_box_->setObjectName("mediaInspector");
    info_box_->setAttribute(Qt::WA_StyledBackground, true);
    info_form_ = new QFormLayout(info_box_);
    info_form_->setContentsMargins(8, 6, 8, 6);
    info_form_->setHorizontalSpacing(10);
    info_form_->setVerticalSpacing(3);
    info_form_->setLabelAlignment(Qt::AlignLeft);
    info_form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    // In a scroll area of its own, never more than ~220 px: the clips keep the room.
    auto* info_scroll = new QScrollArea(this);
    info_scroll->setObjectName("mediaInspectorScroll");
    info_scroll->setWidgetResizable(true);
    info_scroll->setFrameShape(QFrame::NoFrame);
    info_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    info_scroll->setMaximumHeight(220);
    info_scroll->setMinimumHeight(150);
    info_scroll->setWidget(info_box_);
    info_box_->hide();
    info_scroll->hide();
    v->addWidget(info_scroll);

    // 1.5: the thumbnails' size, at the foot of the bin (the drag-and-drop line is the empty bin's own now).
    zoom_row_ = new QWidget(this);
    zoom_row_->setObjectName("mediaZoomRow");
    auto* zh = new QHBoxLayout(zoom_row_);
    zh->setContentsMargins(6, 0, 6, 0);
    zh->setSpacing(8);
    auto* small = new QLabel(QStringLiteral("▫"), zoom_row_);
    small->setProperty("role", "note");
    auto* big = new QLabel(QStringLiteral("◻"), zoom_row_);
    big->setProperty("role", "note");
    zoom_ = new QSlider(Qt::Horizontal, zoom_row_);
    zoom_->setObjectName("mediaZoom");
    zoom_->setRange(80, 240);
    zoom_->setValue(std::clamp(QSettings().value(QStringLiteral("media/cardWidth"), 110).toInt(), 80, 240));
    zoom_->setToolTip(QStringLiteral("Thumbnail size"));
    zoom_->setFocusPolicy(Qt::NoFocus);
    list_view_->set_card_width(zoom_->value());
    connect(zoom_, &QSlider::valueChanged, this, [this](int w) {
        list_view_->set_card_width(w);
        QSettings().setValue(QStringLiteral("media/cardWidth"), w);
        refresh();
    });
    zh->addWidget(small);
    zh->addWidget(zoom_, 1);
    zh->addWidget(big);
    v->addWidget(zoom_row_);

    sort_ = QSettings().value(QStringLiteral("media/sort"), QStringLiteral("newest")).toString();
    set_list_mode(false);
    if (QSettings().value(QStringLiteral("media/listMode"), false).toBool())   // the view last used, once the window is up
        QMetaObject::invokeMethod(this, [this] { if (!sidebar_) set_list_mode(true); }, Qt::QueuedConnection);
    rebuild_bins();
    show_info(QSettings().value(QStringLiteral("media/infoOpen"), false).toBool());
}

void MediaPanel::set_list_mode(bool list) {
    if (sidebar_ && list) {   // the table needs a wide rail: it leaves the sidebar for it
        set_sidebar(false);
        QSettings().setValue(QStringLiteral("media/sidebar"), false);
    }
    list_view_->setProperty("poster", studio_ && sidebar_ && !list);
    const bool was = list_;
    list_ = list;
    if (list != was) QSettings().setValue(QStringLiteral("media/listMode"), list);
    grid_btn_->setChecked(!list);
    list_btn_->setChecked(list);
    if (zoom_row_) zoom_row_->setVisible(!list && !sidebar_);
    if (list) {
        list_view_->setViewMode(QListView::ListMode);
        list_view_->setIconSize(QSize(64, 40));
        list_view_->setGridSize(QSize());
        list_view_->setSpacing(2);
    } else if (sidebar_) {   // 1.5 final: rows, a 64 x 36 frame beside the name
        list_view_->setViewMode(QListView::ListMode);
        list_view_->setIconSize(studio_ ? QSize(192,108) : QSize(64, 36));
        list_view_->setGridSize(QSize());
        list_view_->setSpacing(1);
    } else {
        list_view_->setViewMode(QListView::IconMode);
        list_view_->setSpacing(0);
        list_view_->fit_grid();
    }
    list_view_->setDragEnabled(true);   // IconMode resets the drag settings
    list_view_->setDragDropMode(QAbstractItemView::DragOnly);
    list_view_->setMovement(QListView::Static);
    // 1.5: the list is the metadata table; the thumbnails are the cards.
    if (table_) {
        table_->setVisible(list);
        list_view_->setVisible(!list);
    }
    // The table needs room: the sidebar widens for it (as wide as the window allows) and comes back after.
    if (QWidget* rail = parentWidget(); rail && list != was && rail->objectName() == QLatin1String("railLeft")) {
        if (list && rail->width() < 460 && window() && window()->width() >= 1280) {
            rail_before_list_ = rail->width();
            rail->setFixedWidth(460);
        } else if (!list && rail_before_list_ > 0) {
            rail->setFixedWidth(rail_before_list_);
            rail_before_list_ = 0;
        }
    }
    refresh();
}

void MediaPanel::set_sidebar(bool on) {
    if (on && list_) set_list_mode(false);
    sidebar_ = on;
    setProperty("sidebar", on);
    for (QWidget* w : std::initializer_list<QWidget*>{head_, search_, kind_seg_, zoom_row_, bin_head_, info_btn_}) {
        if (w) w->setVisible(!on);
    }
    if (on) {
        info_box_->hide();
        if (auto* sc = findChild<QScrollArea*>(QStringLiteral("mediaInspectorScroll"))) sc->hide();
        if (search_) search_->clear();
        if (kind_ != QLatin1String("all")) show_kind(QStringLiteral("all"));
    } else {
        show_info(QSettings().value(QStringLiteral("media/infoOpen"), false).toBool());
    }
    clips_head_->setVisible(on);
    if (on && studio_) search_->show();
    if (QWidget* rail = parentWidget(); rail && rail->objectName() == QLatin1String("railLeft"))
        rail->setFixedWidth(on ? 240 : 264);   // the board's sidebar; the full panel's header needs 264
    set_list_mode(false);   // the rows (on) or the cards (off)
    rebuild_bins();
}

void MediaPanel::set_studio(bool enabled) {
    studio_ = enabled;
    if (!sidebar_) return;
    if (!enabled) search_->clear();
    search_->setVisible(enabled);
    set_list_mode(false);
}

void MediaPanel::set_open_path(const QString& path) {
    const QString p = path.isEmpty() ? QString() : MediaLibrary::clean(path);
    if (p != open_path_) {   // another shot opened: the selection follows it
        list_view_->clearSelection();
        if (table_) table_->clearSelection();
    }
    open_path_ = p;
    refresh();
}

void MediaPanel::set_thumb(const QString& path, const QImage& thumb) {
    if (thumb.isNull()) return;
    const QString p = MediaLibrary::clean(path);
    // 1.5 (fix): saved in both cases. A thumb() asked for first remembers its miss, and the scan's thumbnail
    // replaced that miss in memory only, so a movie's card was blank again in the next session.
    QDir().mkpath(thumb_dir());
    thumb.save(thumb_file(p));   // the next session has it before the shot is opened
    for (auto& [k, img] : thumbs_)
        if (k == p) {
            img = thumb;
            refresh();
            return;
        }
    thumbs_.emplace_back(p, thumb);
    refresh();
}

QImage MediaPanel::thumb(const QString& path) const {
    const QString p = MediaLibrary::clean(path);
    for (const auto& [k, img] : thumbs_)
        if (k == p) return img;
    QImage img(thumb_file(p));
    QString still = QFileInfo(p).isFile() && MediaLibrary::kind_of(p) == "still" ? p : QString();
    if (img.isNull() && still.isEmpty() && QFileInfo(p).isDir()) {   // a folder of frames: its first frame
        QStringList filters;
        for (const auto& s : frame_suffixes()) filters << QStringLiteral("*") + QString::fromStdString(s);
        const QStringList first = QDir(p).entryList(filters, QDir::Files, QDir::Name);
        if (!first.isEmpty()) still = QDir(p).filePath(first.front());
    }
    if (img.isNull() && !still.isEmpty()) {
        QImageReader r(still);   // a still never opened: read small (JPEG decodes at a fraction of its size)
        r.setAutoTransform(true);
        const QSize s = r.size();
        if (s.isValid()) r.setScaledSize(s.scaled(176, 100, Qt::KeepAspectRatioByExpanding));
        img = r.read();
    }
    thumbs_.emplace_back(p, img);   // a miss is remembered too (a movie before it is opened)
    return img;
}

// 1.5: the hover frames, kept beside the thumbnail on disk (<sha1>_s0.png ... _s7.png).
void MediaPanel::set_strip(const QString& path, const std::vector<QImage>& frames) {
    if (frames.empty()) return;
    const QString p = MediaLibrary::clean(path);
    QDir().mkpath(thumb_dir());
    const QString base = thumb_file(p).chopped(4);
    for (std::size_t i = 0; i < frames.size(); ++i) frames[i].save(base + QStringLiteral("_s%1.png").arg(i));
    for (auto& [k, f] : strips_)
        if (k == p) {
            f = frames;
            return;
        }
    strips_.emplace_back(p, frames);
}

std::vector<QImage> MediaPanel::strip(const QString& path) const {
    const QString p = MediaLibrary::clean(path);
    for (const auto& [k, f] : strips_)
        if (k == p) return f;
    std::vector<QImage> f;
    const QString base = thumb_file(p).chopped(4);
    for (int i = 0; i < 16; ++i) {
        QImage img(base + QStringLiteral("_s%1.png").arg(i));
        if (img.isNull()) break;
        f.push_back(img);
    }
    strips_.emplace_back(p, f);
    return f;
}

void MediaPanel::set_busy(const QStringList& paths) {
    QStringList clean;
    for (const QString& p : paths) clean << MediaLibrary::clean(p);
    if (clean == busy_) return;
    busy_ = clean;
    refresh();
}

void MediaPanel::set_progress(int done, int total) {
    const bool on = total > 0 && done < total;
    progress_row_->setVisible(on);
    if (!on) return;
    progress_text_->setText(QStringLiteral("Analysing %1 of %2").arg(done + 1).arg(total));
    progress_bar_->setRange(0, total);
    progress_bar_->setValue(done);
}

void MediaPanel::show_info(bool on) {
    info_box_->setVisible(on);
    if (auto* sc = findChild<QScrollArea*>(QStringLiteral("mediaInspectorScroll"))) sc->setVisible(on);
    info_btn_->setText(on ? QStringLiteral("Clip info ▾") : QStringLiteral("Clip info ▸"));
    QSettings().setValue(QStringLiteral("media/infoOpen"), on);
    if (on) update_inspector();
}

QIcon MediaPanel::icon_for(const MediaClip& c) const { return card_icon(c, nullptr, -1.0); }

QIcon MediaPanel::card_icon(const MediaClip& c, const QImage* frame, double playhead) const {
    const QSize sz = list_ ? QSize(64, 40) : list_view_->iconSize();
    const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    QPixmap pm(sz * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(theme_colour(QStringLiteral("card")));
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, sz.width(), sz.height()), 2, 2);
    p.setClipPath(clip);
    const bool offline = c.offline();
    const QImage t = frame ? *frame : thumb(c.path);
    if (!t.isNull()) {
        const QImage s = t.scaled(sz, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.drawImage(QPoint((sz.width() - s.width()) / 2, (sz.height() - s.height()) / 2), s);
    } else {
        p.setPen(theme_colour(QStringLiteral("ink-4")));
        p.drawText(QRect(QPoint(0, 0), sz), Qt::AlignCenter, c.kind == "movie" ? QStringLiteral("▶") : QStringLiteral("□"));
    }
    // 1.5: a clip whose file is gone: dimmed and said, as an NLE's offline media.
    if (offline) {
        QColor veil = theme_colour(QStringLiteral("bg"));   // 15 Dec 2026: a dark veil and the theme's red word, not a red block
        veil.setAlpha(200);
        p.fillRect(QRect(QPoint(0, 0), sz), veil);
        QFont of = p.font();
        of.setPixelSize(list_ || sidebar_ ? 8 : 11);
        of.setBold(true);
        p.setFont(of);
        p.setPen(theme_colour(QStringLiteral("bad")));
        p.drawText(QRect(QPoint(0, 0), sz), Qt::AlignCenter, QStringLiteral("OFFLINE"));
    }
    // 1.5: being looked at (thumbnail, hover frames, metadata): a veil and a word.
    const bool busy = busy_.contains(c.path);
    if (busy && !offline) {
        p.fillRect(QRect(QPoint(0, 0), sz), QColor(0, 0, 0, 120));
        QFont bf = p.font();
        bf.setPixelSize(list_ ? 8 : 10);
        p.setFont(bf);
        p.setPen(QColor(0xee, 0xee, 0xee));
        p.drawText(QRect(QPoint(0, 0), sz), Qt::AlignCenter, QStringLiteral("Analysing…"));
    }
    // 1.5: scrubbing: where in the clip the frame is.
    if (playhead >= 0.0) {
        const double x = 2.0 + playhead * (sz.width() - 4.0);
        p.setPen(QPen(theme_colour(QStringLiteral("playhead")), 2));
        p.drawLine(QPointF(x, 0), QPointF(x, sz.height()));
    }
    // 1.5: the clip colour, a band along the foot.
    if (const QColor cc = clip_colour(c.colour); cc.isValid()) p.fillRect(QRect(0, sz.height() - 4, sz.width(), 4), cc);
    p.setClipping(false);
    // 1.5 final: in the sidebar the frame is the clip; its length is on the row, and the bins say the rest.
    if (sidebar_) {
        p.end();
        return QIcon(pm);
    }
    // The type, top left.
    QFont f = p.font();
    f.setPixelSize(list_ ? 8 : 9);
    f.setBold(true);
    p.setFont(f);
    const QString b = c.badge();
    const QRect br = QFontMetrics(f).boundingRect(b).adjusted(-4, -2, 4, 2);
    const QRect at(4, 4, br.width(), br.height());
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 170));
    p.drawRoundedRect(at, 3, 3);
    p.setPen(QColor(0xdd, 0xdd, 0xdd));
    p.drawText(at, Qt::AlignCenter, b);
    // 1.5: its flag, beside the type: a good take or a bad one.
    if (!c.flag.isEmpty()) {
        const bool good = c.flag == QLatin1String("good");
        const QRect fr(at.right() + 4, at.top(), at.height(), at.height());
        p.setPen(Qt::NoPen);
        p.setBrush(theme_colour(good ? QStringLiteral("ok") : QStringLiteral("bad")));
        p.drawEllipse(fr);
        p.setPen(Qt::white);
        p.drawText(fr, Qt::AlignCenter, good ? QStringLiteral("✓") : QStringLiteral("✕"));
    }
    // The smart bins it is in, top right.
    int x = sz.width() - 10;
    for (auto [on, key] : {std::pair{c.delivered, MediaLibrary::kDelivered}, std::pair{c.dead_pixels, MediaLibrary::kDeadPixels},
                           std::pair{c.crushed, MediaLibrary::kCrushed}, std::pair{c.clipped, MediaLibrary::kClipped}})
        if (on) {
            p.setPen(QPen(QColor(0, 0, 0, 140), 1));
            p.setBrush(smart_dot(key));
            p.drawEllipse(QPointF(x, 9), 3.5, 3.5);
            x -= 10;
        }
    // Its own settings: the version in use, bottom left.
    if (c.has_settings()) {
        const QString vn = c.version_name();
        const QRect vr = QFontMetrics(f).boundingRect(vn).adjusted(-4, -2, 4, 2);
        const QRect vat(4, sz.height() - vr.height() - 6, vr.width(), vr.height());
        p.setPen(Qt::NoPen);
        p.setBrush(theme_colour(QStringLiteral("accent-dim")));
        p.drawRoundedRect(vat, 2, 2);
        p.setPen(Qt::white);
        p.drawText(vat, Qt::AlignCenter, vn);
    }
    // 1.5: its length, bottom right, as a bin card shows it ("0:04", "97 f").
    if (!c.length.isEmpty() && !list_) {
        const QRect lr = QFontMetrics(f).boundingRect(c.length).adjusted(-4, -2, 4, 2);
        const QRect lat(sz.width() - lr.width() - 4, sz.height() - lr.height() - 6, lr.width(), lr.height());
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        p.drawRoundedRect(lat, 3, 3);
        p.setPen(QColor(0xdd, 0xdd, 0xdd));
        p.drawText(lat, Qt::AlignCenter, c.length);
    }
    // The shot on screen: a gold frame.
    if (c.path == open_path_) {
        p.setPen(QPen(theme_colour(QStringLiteral("playhead")), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(1, 1, sz.width() - 2, sz.height() - 2), 2, 2);
    }
    QIcon icon;   // the same picture selected: Qt would tint it with the selection colour
    icon.addPixmap(pm, QIcon::Normal);
    icon.addPixmap(pm, QIcon::Selected);
    return icon;
}

void MediaPanel::refresh() {
    const QStringList keep = list_view_ ? selected() : QStringList();
    hover_path_.clear();
    auto shown = lib_->in(bin_, search_ ? search_->text().trimmed() : QString());
    if (kind_ != QLatin1String("all"))   // 1.5: the kind filter
        std::erase_if(shown, [this](const MediaClip* c) { return c->kind != kind_; });
    if (sort_ == QLatin1String("name"))
        std::stable_sort(shown.begin(), shown.end(), [](const MediaClip* a, const MediaClip* b) {
            return QString::localeAwareCompare(a->name(), b->name()) < 0;
        });
    else if (sort_ == QLatin1String("kind"))
        std::stable_sort(shown.begin(), shown.end(), [](const MediaClip* a, const MediaClip* b) { return a->kind < b->kind; });
    else if (sort_ == QLatin1String("colour"))
        std::stable_sort(shown.begin(), shown.end(), [](const MediaClip* a, const MediaClip* b) {
            auto rank = [](const QString& k) {
                for (std::size_t i = 0; i < clip_colours().size(); ++i)
                    if (k == QLatin1String(clip_colours()[i].key)) return int(i);
                return 99;
            };
            return rank(a->colour) < rank(b->colour);
        });
    list_view_->clear();
    const QFontMetrics fm(list_view_->font());
    const int text_w = list_ || sidebar_ ? std::max(60, list_view_->viewport()->width() - (studio_ && sidebar_ ? 26 : 90)) : std::max(40, list_view_->gridSize().width() - 12);
    for (const MediaClip* c : shown) {
        const QString what = c->kind == "folder" ? QStringLiteral("Image sequence")
                             : c->kind == "movie" ? QStringLiteral("Video")
                                                  : QStringLiteral("Image");
        // 1.5: the name on one line (elided, whole on hover), then its size; the list adds its kind and length.
        QString sub = c->offline() ? QStringLiteral("Offline") : !c->info.isEmpty() ? c->info : what;
        if (sidebar_ && !c->offline()) {   // "0:30 · 1920 × 1080"
            QStringList parts;
            if (!c->length.isEmpty()) parts << c->length;
            parts << (!c->info.isEmpty() ? c->info : what);
            sub = parts.join(QStringLiteral(" · "));
        }
        if (list_) {
            QStringList parts{what};
            if (!c->info.isEmpty()) parts << c->info;
            if (!c->length.isEmpty()) parts << c->length;
            sub = parts.join(QStringLiteral("  ·  "));
        }
        const QString name = fm.elidedText(c->name(), Qt::ElideMiddle, text_w);
        auto* it = new QListWidgetItem(icon_for(*c), name + QLatin1Char('\n') + fm.elidedText(sub, Qt::ElideRight, text_w), list_view_);
        it->setData(Qt::UserRole, c->path);
        QString tip = c->name() + QLatin1Char('\n') + QDir::toNativeSeparators(c->path);
        if (c->offline()) tip += QStringLiteral("\nOffline: the file is not there. Right-click > Relink…");
        if (!c->info.isEmpty() || !c->length.isEmpty())
            tip += QLatin1Char('\n') + QStringList{what, c->info, c->length}.filter(QRegularExpression(QStringLiteral(".+"))).join(QStringLiteral(" · "));
        if (c->scanned())   // 1.2.6: what the scan on import found
            tip += QStringLiteral("\nClipped highlights %1 % · crushed shadows %2 %")
                       .arg(c->clipped_pct, 0, 'f', c->clipped_pct < 1.0 ? 2 : 1)
                       .arg(c->crushed_pct, 0, 'f', c->crushed_pct < 1.0 ? 2 : 1);
        it->setToolTip(tip + QStringLiteral("\nDrag onto the viewer, or double-click, to open"));
        if (sidebar_) it->setSizeHint(QSize(list_view_->viewport()->width() - 4, studio_ ? 158 : 46));
        else if (!list_) it->setSizeHint(list_view_->gridSize());
        if (keep.isEmpty() ? c->path == open_path_ : keep.contains(c->path)) it->setSelected(true);
    }
    fill_table(shown);
    if (table_)
        for (int i = 0; i < table_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* it = table_->topLevelItem(i);
            const QString p = it->data(0, Qt::UserRole).toString();
            if (keep.isEmpty() ? p == open_path_ : keep.contains(p)) it->setSelected(true);
        }
    QString name = bin_ == MediaLibrary::kAll       ? QStringLiteral("All media")
                   : bin_ == MediaLibrary::kClipped ? QStringLiteral("Clipped highlights")
                   : bin_ == MediaLibrary::kCrushed ? QStringLiteral("Crushed shadows")
                   : bin_ == MediaLibrary::kDelivered ? QStringLiteral("Delivered")
                   : bin_ == MediaLibrary::kDeadPixels ? QStringLiteral("Dead pixels")
                                                      : MediaLibrary::bin_leaf(bin_);
    bin_title_->setText(name);
    bin_title_->setToolTip(bin_.startsWith("smart:") || bin_ == MediaLibrary::kAll ? QString() : bin_);
    bin_count_->setText(QStringLiteral("%1 %2").arg(shown.size()).arg(shown.size() == 1 ? "clip" : "clips"));
    list_view_->empty_text = lib_->clips().empty()
                                 ? QStringLiteral("Drop videos, images or image sequences here\n\nor double-click to import")
                                 : QStringLiteral("Nothing here matches");
    list_view_->viewport()->update();
    rebuild_bins();
    update_inspector();
}

void MediaPanel::fill_table(const std::vector<const MediaClip*>& shown) {
    if (!table_) return;
    table_->setSortingEnabled(false);
    table_->clear();
    const QColor bad = theme_colour(QStringLiteral("bad"));
    auto col = [this](const char* k) { return table_->column(k); };
    for (const MediaClip* c : shown) {
        auto* it = new ClipRow(table_);
        it->setData(0, Qt::UserRole, c->path);
        it->setIcon(0, card_icon(*c, nullptr, -1.0));
        auto set = [&](const char* key, const QString& text, const QVariant& sort = {}) {
            const int i = col(key);
            it->setText(i, text);
            it->setToolTip(i, text);
            if (sort.isValid()) it->setData(i, Qt::UserRole + 1, sort);
        };
        const QString what = c->kind == "folder" ? QStringLiteral("Sequence") : c->kind == "movie" ? QStringLiteral("Video") : QStringLiteral("Image");
        set("name", c->name(), c->name().toLower());
        set("type", c->badge().isEmpty() ? what : what + QStringLiteral(" · ") + c->badge());
        const double secs = c->meta.value("seconds").toDouble(-1);
        const int frames = c->meta.value("frames").toInt(0);
        set("duration", c->length, secs >= 0 ? QVariant(secs) : QVariant(double(frames)));
        set("frames", frames > 0 ? QString::number(frames) : QString(), double(frames));
        set("fps", fps_text(c->meta.value("fps").toDouble()), c->meta.value("fps").toDouble());
        const int w = c->meta.value("width").toInt(), h = c->meta.value("height").toInt();
        set("resolution", w > 0 ? QStringLiteral("%1 × %2").arg(w).arg(h) : c->info, double(w) * double(h));
        QString codec = c->meta_text("codec");
        if (codec.isEmpty()) codec = c->meta_text("format");
        set("codec", codec);
        QString bits = c->meta_text("bits");
        if (!bits.isEmpty()) bits += QStringLiteral("-bit");
        if (const QString ch = c->meta_text("chroma"); !ch.isEmpty()) bits += QStringLiteral(" ") + ch;
        set("bits", bits, c->meta.value("bits").toDouble());
        QStringList cs;
        for (const char* k : {"primaries", "transfer"})
            if (const QString t = c->meta_text(k); !t.isEmpty()) cs << pretty_tag(t);
        set("colour_space", cs.join(QStringLiteral(" · ")));
        set("timecode", c->meta_text("timecode"));
        set("reel", c->meta_text("reel"));
        QString cname;
        for (const auto& cc : clip_colours())
            if (c->colour == QLatin1String(cc.key)) cname = QString::fromLatin1(cc.name);
        set("label", cname);
        if (const QColor cc = clip_colour(c->colour); cc.isValid()) {
            QPixmap dot(10, 10);
            dot.fill(Qt::transparent);
            QPainter dp(&dot);
            dp.setRenderHint(QPainter::Antialiasing);
            dp.setPen(Qt::NoPen);
            dp.setBrush(cc);
            dp.drawEllipse(1, 1, 8, 8);
            it->setIcon(col("label"), QIcon(dot));
        }
        set("flag", c->flag == QLatin1String("good") ? QStringLiteral("✓ Good") : c->flag == QLatin1String("bad") ? QStringLiteral("✕ Bad") : QString());
        set("path", QDir::toNativeSeparators(c->path));
        if (c->offline()) {
            for (int i = 0; i < table_->columnCount(); ++i) it->setForeground(i, bad);
            it->setToolTip(0, c->name() + QStringLiteral(" — offline: the file is not there. Right-click > Relink…"));
        }
        if (c->path == open_path_) {
            QFont bf = it->font(0);
            bf.setBold(true);
            it->setFont(0, bf);
        }
    }
    table_->setSortingEnabled(true);
}

void MediaPanel::update_inspector() {
    if (!info_box_ || info_box_->isHidden()) return;
    const QStringList sel = selected();
    const QString p = !sel.isEmpty() ? sel.front() : open_path_;
    inspected_ = p;
    while (info_form_->rowCount() > 0) info_form_->removeRow(0);
    const MediaClip* c = p.isEmpty() ? nullptr : lib_->find(p);
    auto row = [this](const QString& k, const QString& val, const char* state = nullptr) {
        if (val.isEmpty()) return;
        auto* kl = new QLabel(k, info_box_);
        kl->setProperty("role", "media-info-key");
        auto* vl = new QLabel(val, info_box_);
        vl->setProperty("role", "media-info-val");
        if (state) vl->setProperty("state", state);
        vl->setWordWrap(true);
        vl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        vl->setToolTip(val);
        info_form_->addRow(kl, vl);
    };
    if (!c) {
        row(QStringLiteral("Clip"), QStringLiteral("Select a clip to see what it is"));
        return;
    }
    if (sel.size() > 1) row(QStringLiteral("Selected"), QStringLiteral("%1 clips (the first shown)").arg(sel.size()));
    row(QStringLiteral("Name"), c->name());
    if (!c->label.isEmpty()) row(QStringLiteral("File"), c->file_name());
    row(QStringLiteral("Where"), QDir::toNativeSeparators(QFileInfo(c->path).absolutePath()));
    if (c->offline()) row(QStringLiteral("Status"), QStringLiteral("Offline: not found. Right-click > Relink…"), "bad");
    const QString what = c->kind == "folder" ? QStringLiteral("Image sequence") : c->kind == "movie" ? QStringLiteral("Video") : QStringLiteral("Image");
    row(QStringLiteral("Type"), what + QStringLiteral(" · ") + c->badge());
    row(QStringLiteral("Duration"), c->length);
    if (c->kind == "folder" && c->meta.contains("first"))
        row(QStringLiteral("Frames"), QStringLiteral("%1 – %2 (%3)").arg(c->meta_text("first"), c->meta_text("last"), c->meta_text("frames")));
    else
        row(QStringLiteral("Frames"), c->meta_text("frames"));
    row(QStringLiteral("FPS"), fps_text(c->meta.value("fps").toDouble()));
    const int w = c->meta.value("width").toInt(), h = c->meta.value("height").toInt();
    row(QStringLiteral("Resolution"), w > 0 ? QStringLiteral("%1 × %2").arg(w).arg(h) : c->info);
    row(QStringLiteral("Codec"), c->meta_text("codec"));
    QString bits = c->meta_text("bits");
    if (!bits.isEmpty()) bits += QStringLiteral("-bit");
    if (const QString ch = c->meta_text("chroma"); !ch.isEmpty()) bits += QStringLiteral(" ") + ch;
    if (const QString pf = c->meta_text("pix_fmt"); !pf.isEmpty()) bits += QStringLiteral(" (") + pf + QStringLiteral(")");
    row(QStringLiteral("Bit depth"), bits);
    row(QStringLiteral("Primaries"), pretty_tag(c->meta_text("primaries")));
    row(QStringLiteral("Transfer"), pretty_tag(c->meta_text("transfer")));
    QStringList mr;
    for (const char* k : {"matrix", "range"})
        if (const QString t = c->meta_text(k); !t.isEmpty()) mr << pretty_tag(t);
    row(QStringLiteral("Matrix · range"), mr.join(QStringLiteral(" · ")));
    row(QStringLiteral("Start TC"), c->meta_text("timecode"));
    row(QStringLiteral("Reel"), c->meta_text("reel"));
    if (c->scanned())
        row(QStringLiteral("Scan"), QStringLiteral("clipped %1 % · crushed %2 %")
                                         .arg(c->clipped_pct, 0, 'f', c->clipped_pct < 1.0 ? 2 : 1)
                                         .arg(c->crushed_pct, 0, 'f', c->crushed_pct < 1.0 ? 2 : 1));
    QStringList bins;
    for (const QString& b : c->bins) bins << b;
    row(QStringLiteral("Bins"), bins.join(QStringLiteral(", ")));
    if (c->has_settings()) row(QStringLiteral("Settings"), QStringLiteral("%1 of %2").arg(c->version_name()).arg(c->versions.size()));
    if (busy_.contains(c->path)) row(QStringLiteral("Status"), QStringLiteral("Analysing…"));
}

void MediaPanel::show_kind(const QString& kind) {
    kind_ = kind == QLatin1String("movie") || kind == QLatin1String("still") || kind == QLatin1String("folder") ? kind : QStringLiteral("all");
    if (kind_seg_) kind_seg_->set_on(kind_);
    refresh();
}

void MediaPanel::set_sort(const QString& sort) {
    sort_ = sort == QLatin1String("name") || sort == QLatin1String("kind") || sort == QLatin1String("colour") ? sort : QStringLiteral("newest");
    QSettings().setValue(QStringLiteral("media/sort"), sort_);
    refresh();
}

bool MediaPanel::detect_sequences() { return QSettings().value(QStringLiteral("media/importSequence"), true).toBool(); }

void MediaPanel::set_detect_sequences(bool on) { QSettings().setValue(QStringLiteral("media/importSequence"), on); }

void MediaPanel::show_bin(const QString& bin) {
    bin_ = bin == MediaLibrary::kAll || bin.startsWith("smart:") || lib_->bins().contains(bin) ? bin : QString(MediaLibrary::kAll);
    refresh();
}

void MediaPanel::rebuild_bins() {
    while (QLayoutItem* it = bins_v_->takeAt(0)) {
        if (auto* old = it->widget()) {
            old->hide();   // A detached row can still paint over the new bins before deferred deletion.
            old->deleteLater();
        }
        delete it;
    }
    auto section = [this](const QString& text, bool add) {
        auto* w = new QWidget(bins_box_);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(6, 6, 4, 2);
        auto* l = new QLabel(text, w);
        l->setProperty("role", "media-section");
        h->addWidget(l, 1);
        if (add) {
            auto* b = new QPushButton(QStringLiteral("+"), w);
            b->setObjectName("mediaNewBin");
            b->setProperty("role", "media-add");
            b->setToolTip(QStringLiteral("New bin (right-click a bin for a bin inside it)"));
            b->setFixedSize(22, 20);
            b->setFocusPolicy(Qt::NoFocus);
            connect(b, &QPushButton::clicked, this, [this] {
                bool ok = false;
                const QString n = QInputDialog::getText(this, QStringLiteral("New bin"), QStringLiteral("Name"), QLineEdit::Normal,
                                                        QStringLiteral("Bin"), &ok);
                if (!ok) return;
                show_bin(lib_->create_bin(n));
                if (changed) changed();
            });
            h->addWidget(b);
        }
        bins_v_->addWidget(w);
    };
    auto row = [this](const QString& key, const QString& text, std::optional<QColor> dot, int depth) {
        auto* r = new QWidget(bins_box_);
        r->setObjectName(QStringLiteral("bin:") + key);
        r->setProperty("role", "media-bin");
        r->setProperty("sel", key == bin_);
        r->setAttribute(Qt::WA_StyledBackground, true);
        r->setCursor(Qt::PointingHandCursor);
        r->setProperty("bin", key);
        auto* h = new QHBoxLayout(r);
        h->setContentsMargins(8 + 14 * depth, 4, 8, 4);   // 1.5: a bin inside a bin, indented under it
        h->setSpacing(8);
        auto* d = new QLabel(depth > 0 && !dot ? QStringLiteral("└") : QString(), r);
        d->setFixedWidth(10);
        if (dot) {
            d->setFixedSize(8, 8);
            d->setStyleSheet(QStringLiteral("background:%1;border-radius: 2px;").arg(dot->name()));
        } else {
            d->setProperty("role", "media-folder");
            if (depth == 0) {
                d->setFixedSize(9, 9);
                d->setStyleSheet(QStringLiteral("border: 1px solid %1; border-radius: 2px;").arg(theme_colour("ink-3").name()));
            }
        }
        h->addWidget(d, 0, Qt::AlignVCenter);
        h->addWidget(new QLabel(text, r), 1);
        auto* n = new QLabel(QString::number(lib_->count(key)), r);
        n->setProperty("role", "note");
        h->addWidget(n);
        r->installEventFilter(this);
        r->setAcceptDrops(!key.startsWith("smart:"));   // a clip can be filed in a bin (All media holds it already)
        bins_v_->addWidget(r);
    };
    if (sidebar_) {   // 1.5 final: LIBRARY (All media and what RUDRA found), then the artist's bins
        section(QStringLiteral("LIBRARY"), false);
        row(MediaLibrary::kAll, QStringLiteral("All media"), std::nullopt, 0);
        row(MediaLibrary::kClipped, QStringLiteral("Clipped highlights"), smart_dot(MediaLibrary::kClipped), 0);
        row(MediaLibrary::kDeadPixels, QStringLiteral("Dead pixels"), smart_dot(MediaLibrary::kDeadPixels), 0);
        row(MediaLibrary::kDelivered, QStringLiteral("Delivered"), smart_dot(MediaLibrary::kDelivered), 0);
        if (bin_ == MediaLibrary::kCrushed)
            row(MediaLibrary::kCrushed, QStringLiteral("Crushed shadows"), smart_dot(MediaLibrary::kCrushed), 0);
        section(QStringLiteral("BINS"), true);
        for (const QString& b : lib_->bins_in_order()) row(b, MediaLibrary::bin_leaf(b), std::nullopt, MediaLibrary::bin_depth(b));
    } else {
    section(QStringLiteral("BINS"), true);
    row(MediaLibrary::kAll, QStringLiteral("All media"), std::nullopt, 0);
    for (const QString& b : lib_->bins_in_order()) row(b, MediaLibrary::bin_leaf(b), std::nullopt, 1 + MediaLibrary::bin_depth(b));
    section(QStringLiteral("SMART BINS"), false);
    row(MediaLibrary::kClipped, QStringLiteral("Clipped highlights"), smart_dot(MediaLibrary::kClipped), 0);
    row(MediaLibrary::kCrushed, QStringLiteral("Crushed shadows"), smart_dot(MediaLibrary::kCrushed), 0);
    row(MediaLibrary::kDeadPixels, QStringLiteral("Dead pixels"), smart_dot(MediaLibrary::kDeadPixels), 0);
    row(MediaLibrary::kDelivered, QStringLiteral("Delivered"), smart_dot(MediaLibrary::kDelivered), 0);
    }
    // 1.2.6: what each smart bin holds, on hover (each clip is scanned when it is imported)
    const std::pair<const char*, const char*> tips[] = {
        {MediaLibrary::kClipped, "Clips with blown highlights (0.05 % of the picture or more at code 254+): "
                                 "the shots RUDRA and the AI fill have work in. Found when a clip is imported"},
        {MediaLibrary::kCrushed, "Clips with crushed blacks (0.5 % or more at code 0-1, black bars left out)"},
        {MediaLibrary::kDeadPixels, "Clips where the dead pixel finder found the camera sensor's hot, stuck or dead pixels"},
        {MediaLibrary::kDelivered, "Clips you have rendered a master or a movie of"}};
    for (QWidget* r : findChildren<QWidget*>())
        for (const auto& [key, tip] : tips)
            if (r->property("bin").toString() == QLatin1String(key)) r->setToolTip(QString::fromUtf8(tip));
}

// 1.5: scrubbing a card: the frame under the mouse, from the 8 the scan kept, and a playhead.
void MediaPanel::hover_at(const QPoint& pos) {
    if (list_ || sidebar_) return;
    QListWidgetItem* it = list_view_->itemAt(pos);
    const QString p = it ? it->data(Qt::UserRole).toString() : QString();
    auto restore = [this] {
        if (hover_path_.isEmpty()) return;
        for (int i = 0; i < list_view_->count(); ++i)
            if (list_view_->item(i)->data(Qt::UserRole).toString() == hover_path_)
                if (const MediaClip* c = lib_->find(hover_path_)) list_view_->item(i)->setIcon(icon_for(*c));
        hover_path_.clear();
    };
    const MediaClip* c = p.isEmpty() ? nullptr : lib_->find(p);
    if (!c || c->kind == "still" || c->offline()) {
        restore();
        return;
    }
    const std::vector<QImage> f = strip(p);
    if (f.size() < 2) {
        restore();
        return;
    }
    if (hover_path_ != p) restore();
    const QRect r = list_view_->visualItemRect(it);
    const QSize icon = list_view_->iconSize();
    const int left = r.left() + (r.width() - icon.width()) / 2;
    const double t = std::clamp(double(pos.x() - left) / std::max(1, icon.width()), 0.0, 1.0);
    const std::size_t i = std::min(f.size() - 1, std::size_t(t * double(f.size())));
    it->setIcon(card_icon(*c, &f[i], t));
    hover_path_ = p;
}

bool MediaPanel::key_in_view(QKeyEvent* e) {
    const QStringList sel = selected();
    switch (e->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (!sel.isEmpty() && open) open(sel);
        return true;
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        if (sel.isEmpty()) return true;
        if (QMessageBox::question(this, QStringLiteral("Remove from Media"),
                                  QStringLiteral("Take %1 off Media?\n\nThe files stay on disk.")
                                      .arg(sel.size() == 1 ? QFileInfo(sel.front()).fileName() : QStringLiteral("%1 clips").arg(sel.size()))) ==
            QMessageBox::Yes)
            remove_clips(sel);
        return true;
    case Qt::Key_F2:
        if (sel.size() == 1) {
            const MediaClip* c = lib_->find(sel.front());
            bool ok = false;
            const QString n = QInputDialog::getText(this, QStringLiteral("Rename clip"),
                                                    QStringLiteral("Name in Media (the file keeps its own; empty for the file's)"),
                                                    QLineEdit::Normal, c ? c->name() : QString(), &ok);
            if (ok) rename_clip(sel.front(), n);
        }
        return true;
    default:
        break;
    }
    if (e->matches(QKeySequence::Find)) {
        search_->setFocus();
        search_->selectAll();
        return true;
    }
    return false;
}

int MediaPanel::remove_clips(const QStringList& paths) {
    int n = 0;
    for (const QString& c : paths) n += lib_->remove(c) ? 1 : 0;
    if (n) {
        refresh();
        if (changed) changed();
    }
    return n;
}

void MediaPanel::set_colour(const QStringList& paths, const QString& colour) {
    bool any = false;
    for (const QString& p : paths)
        if (MediaClip* c = lib_->find(p); c && c->colour != colour) {
            c->colour = colour;
            any = true;
        }
    if (any) {
        refresh();
        if (changed) changed();
    }
}

void MediaPanel::set_flag(const QStringList& paths, const QString& flag) {
    bool any = false;
    for (const QString& p : paths)
        if (MediaClip* c = lib_->find(p); c && c->flag != flag) {
            c->flag = flag;
            any = true;
        }
    if (any) {
        refresh();
        if (changed) changed();
    }
}

bool MediaPanel::rename_clip(const QString& path, const QString& label) {
    MediaClip* c = lib_->find(path);
    if (!c) return false;
    const QString l = label.trimmed() == c->file_name() ? QString() : label.trimmed();
    if (l == c->label) return true;
    c->label = l;
    refresh();
    if (changed) changed();
    return true;
}

bool MediaPanel::eventFilter(QObject* o, QEvent* e) {
    // 1.5: the views' keys and the cards' hover.
    if ((o == list_view_ || o == table_) && e->type() == QEvent::KeyPress) {
        if (key_in_view(static_cast<QKeyEvent*>(e))) return true;
        return QWidget::eventFilter(o, e);
    }
    if (o == list_view_->viewport()) {
        if (e->type() == QEvent::MouseMove && !(static_cast<QMouseEvent*>(e)->buttons() & Qt::LeftButton))
            hover_at(static_cast<QMouseEvent*>(e)->position().toPoint());
        else if (e->type() == QEvent::Leave)
            hover_at(QPoint(-1, -1));
        return QWidget::eventFilter(o, e);
    }
    auto* r = qobject_cast<QWidget*>(o);
    const QString key = r ? r->property("bin").toString() : QString();
    if (key.isEmpty()) return QWidget::eventFilter(o, e);
    auto hot = [r](bool on) {
        r->setProperty("drop", on);
        r->style()->unpolish(r);
        r->style()->polish(r);
    };
    switch (e->type()) {
    case QEvent::MouseButtonRelease: {
        auto* me = static_cast<QMouseEvent*>(e);
        if (me->button() == Qt::LeftButton) {
            const QString k = key;
            QMetaObject::invokeMethod(this, [this, k] { show_bin(k); }, Qt::QueuedConnection);   // the row is rebuilt
        } else if (me->button() == Qt::RightButton) {
            bin_menu(key, me->globalPosition().toPoint());
        }
        return true;
    }
    case QEvent::DragEnter: {
        auto* de = static_cast<QDragEnterEvent*>(e);
        if (lib_->bins().contains(key) && de->mimeData()->hasFormat(ClipList::kMime)) {
            de->acceptProposedAction();
            hot(true);
            return true;
        }
        return false;
    }
    case QEvent::DragLeave:
        hot(false);
        return true;
    case QEvent::Drop: {
        auto* de = static_cast<QDropEvent*>(e);
        hot(false);
        if (!lib_->bins().contains(key)) return false;
        bool any = false;
        for (const QString& p : QString::fromUtf8(de->mimeData()->data(ClipList::kMime)).split('\n', Qt::SkipEmptyParts))
            any = lib_->file(p, key) || any;
        de->acceptProposedAction();
        if (any) {
            QMetaObject::invokeMethod(this, [this] { refresh(); }, Qt::QueuedConnection);
            if (changed) changed();
        }
        return true;
    }
    default:
        return QWidget::eventFilter(o, e);
    }
}

void MediaPanel::bin_menu(const QString& bin, const QPoint& global) {
    QMenu m(this);
    if (bin_settings_menu) {
        bin_settings_menu(&m, bin);
        m.addSeparator();
    }
    if (!lib_->bins().contains(bin)) {   // All media or a smart bin: only what applies to its clips
        if (!m.isEmpty()) m.exec(global);
        return;
    }
    // 1.5: bins nest.
    m.addAction(QStringLiteral("New bin inside…"), this, [this, bin] {
        bool ok = false;
        const QString n = QInputDialog::getText(this, QStringLiteral("New bin"), QStringLiteral("Name (inside %1)").arg(MediaLibrary::bin_leaf(bin)),
                                                QLineEdit::Normal, QStringLiteral("Bin"), &ok);
        if (!ok) return;
        show_bin(lib_->create_bin(n, bin));
        if (changed) changed();
    });
    m.addAction(QStringLiteral("Rename bin…"), this, [this, bin] {
        bool ok = false;
        const QString n = QInputDialog::getText(this, QStringLiteral("Rename bin"), QStringLiteral("Name"), QLineEdit::Normal,
                                                MediaLibrary::bin_leaf(bin), &ok);
        QString to = n.trimmed();
        to.replace(QLatin1Char('/'), QLatin1Char('-'));
        if (ok && lib_->rename_bin(bin, to)) {
            const QString parent = MediaLibrary::bin_parent(bin);
            const QString full = parent.isEmpty() ? to : parent + QLatin1Char('/') + to;
            if (bin_ == bin || bin_.startsWith(bin + QLatin1Char('/'))) bin_ = full + bin_.mid(bin.size());
            refresh();
            if (changed) changed();
        }
    });
    QMenu* mv = m.addMenu(QStringLiteral("Move into"));
    if (!MediaLibrary::bin_parent(bin).isEmpty())
        mv->addAction(QStringLiteral("Top level"), this, [this, bin] {
            if (lib_->move_bin(bin, {})) {
                bin_ = MediaLibrary::kAll;
                refresh();
                if (changed) changed();
            }
        });
    for (const QString& other : lib_->bins_in_order()) {
        if (other == bin || other.startsWith(bin + QLatin1Char('/')) || MediaLibrary::bin_parent(bin) == other) continue;
        mv->addAction(QString(MediaLibrary::bin_depth(other) * 2, QLatin1Char(' ')) + MediaLibrary::bin_leaf(other), this, [this, bin, other] {
            if (lib_->move_bin(bin, other)) {
                bin_ = MediaLibrary::kAll;
                refresh();
                if (changed) changed();
            }
        });
    }
    mv->setEnabled(!mv->isEmpty());
    m.addAction(QStringLiteral("Delete bin (its clips stay in All media)"), this, [this, bin] {
        if (lib_->delete_bin(bin)) {
            if (bin_ == bin || bin_.startsWith(bin + QLatin1Char('/'))) bin_ = MediaLibrary::kAll;
            refresh();
            if (changed) changed();
        }
    });
    m.exec(global);
}

QStringList MediaPanel::selected() const {
    QStringList out;
    if (list_ && table_) {
        for (int i = 0; i < table_->topLevelItemCount(); ++i)
            if (table_->topLevelItem(i)->isSelected()) out << table_->topLevelItem(i)->data(0, Qt::UserRole).toString();
        return out;
    }
    for (int i = 0; i < list_view_->count(); ++i)
        if (list_view_->item(i)->isSelected()) out << list_view_->item(i)->data(Qt::UserRole).toString();
    return out;
}

void MediaPanel::select(const QStringList& paths) {
    QStringList clean;
    for (const QString& p : paths) clean << MediaLibrary::clean(p);
    for (int i = 0; i < list_view_->count(); ++i)
        list_view_->item(i)->setSelected(clean.contains(list_view_->item(i)->data(Qt::UserRole).toString()));
    if (table_)
        for (int i = 0; i < table_->topLevelItemCount(); ++i)
            table_->topLevelItem(i)->setSelected(clean.contains(table_->topLevelItem(i)->data(0, Qt::UserRole).toString()));
}

int MediaPanel::clear_kind(const QString& kind) {
    QStringList gone;
    for (const MediaClip& c : lib_->clips())
        if (kind.isEmpty() || c.kind == kind) gone << c.path;
    int n = 0;
    for (const QString& p : gone) n += lib_->remove(p) ? 1 : 0;
    if (n) {
        refresh();
        if (changed) changed();
    }
    return n;
}

void MediaPanel::context_menu(const QPoint& at) {   // kept for callers: the grid's own position
    QListWidgetItem* it = list_view_->itemAt(at);
    const QPoint g = list_view_->viewport()->mapToGlobal(at);
    if (!it) return panel_menu(g);
    clip_menu(selected(), g);
}

// The panel's own commands: the ⋯ button and a right click on an empty part of the bin.
void MediaPanel::panel_menu(const QPoint& global) {
    QMenu m(this);
    if (import_media) m.addAction(QStringLiteral("Import…  (Ctrl+I)"), this, [this] { import_media(); });
    QMenu* sort = m.addMenu(QStringLiteral("Sort by"));
    for (const auto& [key, words] : std::vector<std::pair<QString, QString>>{{QStringLiteral("newest"), QStringLiteral("Newest first")},
                                                                             {QStringLiteral("name"), QStringLiteral("Name")},
                                                                             {QStringLiteral("kind"), QStringLiteral("Type")},
                                                                             {QStringLiteral("colour"), QStringLiteral("Clip colour")}}) {
        QAction* a = sort->addAction(words, this, [this, key] { set_sort(key); });
        a->setCheckable(true);
        a->setChecked(sort_ == key);
    }
    QAction* seq = m.addAction(QStringLiteral("Detect image sequences on import"), this, [](bool on) { set_detect_sequences(on); });
    seq->setCheckable(true);
    seq->setChecked(detect_sequences());
    QAction* info = m.addAction(QStringLiteral("Clip info"), this, [this](bool on) { show_info(on); });
    info->setCheckable(true);
    info->setChecked(!info_box_->isHidden());
    info->setEnabled(!sidebar_);
    // 1.5 final: the sidebar (Photos) or the full panel (search, the kind filter, cards and the table).
    QAction* side = m.addAction(QStringLiteral("Simple sidebar"), this, [this](bool on) {
        set_sidebar(on);
        QSettings().setValue(QStringLiteral("media/sidebar"), on);
    });
    side->setObjectName(QStringLiteral("mediaSidebarAction"));
    side->setCheckable(true);
    side->setChecked(sidebar_);
    if (sidebar_) m.addAction(QStringLiteral("Show as a list"), this, [this] { set_list_mode(true); });
    int offline = 0;
    for (const MediaClip& c : lib_->clips()) offline += c.offline() ? 1 : 0;
    if (relink_offline) {
        QAction* r = m.addAction(QStringLiteral("Relink offline clips… (%1)").arg(offline), this, [this] { relink_offline(); });
        r->setEnabled(offline > 0);
    }
    m.addSeparator();
    QMenu* clr = m.addMenu(QStringLiteral("Clear from Media"));
    clr->setObjectName(QStringLiteral("mediaClearMenu"));
    for (const auto& [kind, words] : std::vector<std::pair<QString, QString>>{
             {QString(), QStringLiteral("Everything")},
             {QStringLiteral("movie"), QStringLiteral("Videos")},
             {QStringLiteral("still"), QStringLiteral("Images")},
             {QStringLiteral("folder"), QStringLiteral("Image sequences")}}) {
        int count = 0;
        for (const MediaClip& c : lib_->clips()) count += (kind.isEmpty() || c.kind == kind) ? 1 : 0;
        QAction* a = clr->addAction(QStringLiteral("%1 (%2)").arg(words).arg(count), this, [this, kind, words, count] {
            if (QMessageBox::question(this, QStringLiteral("Clear from Media"),
                                      QStringLiteral("Take %1 off Media (%2 clip%3)?\n\nThe files stay on disk, and the "
                                                     "shot on screen stays open.")
                                          .arg(words.toLower()).arg(count).arg(count == 1 ? "" : "s")) == QMessageBox::Yes)
                clear_kind(kind);
        });
        a->setEnabled(count > 0);
    }
    if (clear_vram) {
        QAction* v = m.addAction(QStringLiteral("Clear VRAM"), this, [this] { clear_vram(); });
        v->setToolTip(QStringLiteral("Frees the GPU memory RUDRA holds: the AI fill preview model, and the learned model's "
                                     "cache (it loads again by itself)"));
    }
    m.exec(global);
}

void MediaPanel::clip_menu(const QStringList& sel, const QPoint& global) {
    if (sel.isEmpty()) return;
    QMenu m(this);
    const QString p = sel.front();
    const MediaClip* first = lib_->find(p);
    const QString n = sel.size() > 1 ? QStringLiteral(" (%1 clips)").arg(sel.size()) : QString();
    m.addAction(QStringLiteral("Open in viewer") + n + QStringLiteral("\tEnter"), this, [this, sel] { if (open) open(sel); });
    if (batch) m.addAction(QStringLiteral("Add to queue") + n, this, [this, sel] { batch(sel); });
    if (settings_menu) settings_menu(m.addMenu(QStringLiteral("Settings")), sel);
    m.addSeparator();
    // 1.5: triage, as a colorist does in a bin: a clip colour and a flag.
    QMenu* colours = m.addMenu(QStringLiteral("Clip colour"));
    colours->setObjectName(QStringLiteral("mediaColourMenu"));
    for (const auto& cc : clip_colours()) {
        QPixmap dot(12, 12);
        dot.fill(Qt::transparent);
        QPainter dp(&dot);
        dp.setRenderHint(QPainter::Antialiasing);
        dp.setPen(Qt::NoPen);
        dp.setBrush(QColor(cc.rgb));
        dp.drawEllipse(1, 1, 10, 10);
        dp.end();
        const QString key = QString::fromLatin1(cc.key);
        QAction* a = colours->addAction(QIcon(dot), QString::fromLatin1(cc.name), this, [this, sel, key] { set_colour(sel, key); });
        a->setCheckable(true);
        a->setChecked(first && first->colour == key);
    }
    colours->addSeparator();
    colours->addAction(QStringLiteral("None"), this, [this, sel] { set_colour(sel, {}); });
    QMenu* flags = m.addMenu(QStringLiteral("Flag"));
    for (const auto& [key, words] : std::vector<std::pair<QString, QString>>{{QStringLiteral("good"), QStringLiteral("✓  Good take")},
                                                                             {QStringLiteral("bad"), QStringLiteral("✕  Bad take")},
                                                                             {QString(), QStringLiteral("No flag")}}) {
        QAction* a = flags->addAction(words, this, [this, sel, key] { set_flag(sel, key); });
        a->setCheckable(!key.isEmpty());
        a->setChecked(first && !key.isEmpty() && first->flag == key);
    }
    if (sel.size() == 1)
        m.addAction(QStringLiteral("Rename in Media…\tF2"), this, [this, p, first] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, QStringLiteral("Rename clip"),
                                                       QStringLiteral("Name in Media (the file keeps its own; empty for the file's)"),
                                                       QLineEdit::Normal, first ? first->name() : QString(), &ok);
            if (ok) rename_clip(p, name);
        });
    if (!lib_->bins().isEmpty()) {
        QMenu* mv = m.addMenu(QStringLiteral("Add to bin"));
        for (const QString& b : lib_->bins_in_order())
            mv->addAction(QString(MediaLibrary::bin_depth(b) * 2, QLatin1Char(' ')) + MediaLibrary::bin_leaf(b), this, [this, sel, b] {
                bool any = false;
                for (const QString& c : sel) any = lib_->file(c, b) || any;
                if (any) {
                    refresh();
                    if (changed) changed();
                }
            });
    }
    m.addSeparator();
    // 1.5: a clip whose file moved: find it again; its bins, settings and colour go with it.
    if (sel.size() == 1 && relink_one) {
        QAction* r = m.addAction(first && first->offline() ? QStringLiteral("Relink… (offline)") : QStringLiteral("Relink…"),
                                 this, [this, p] { relink_one(p); });
        r->setToolTip(QStringLiteral("Point this clip at its file where it is now"));
    }
    m.addAction(QStringLiteral("Reveal in folder"), this, [p] {
        const QFileInfo fi(p);
        QUrl u = QUrl::fromLocalFile(fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath());
        QMetaObject::invokeMethod(qApp, [u] { QDesktopServices::openUrl(u); }, Qt::QueuedConnection);
    });
    if (lib_->bins().contains(bin_))
        m.addAction(QStringLiteral("Remove from this bin") + n, this, [this, sel] {
            bool any = false;
            for (const QString& c : sel) any = lib_->unfile(c, bin_) || any;
            if (any) {
                refresh();
                if (changed) changed();
            }
        });
    m.addAction(QStringLiteral("Remove from Media (the files stay on disk)") + n + QStringLiteral("\tDel"), this,
                [this, sel] { remove_clips(sel); });
    m.addSeparator();
    if (import_media) m.addAction(QStringLiteral("Import…"), this, [this] { import_media(); });
    m.exec(global);
}

QStringList media_import_paths(const QStringList& picked, bool sequences, QStringList* notes) {
    QStringList out;
    auto add = [&out](const QString& p) {
        const QString c = MediaLibrary::clean(p);
        if (!out.contains(c)) out << c;
    };
    for (const QString& p : picked) {
        if (!sequences || MediaLibrary::kind_of(p) != QStringLiteral("still")) {
            add(p);
            continue;
        }
        const auto seq = numbered_sequence_of(std::filesystem::path(p.toStdWString()));
        if (seq.size() < 2) {   // not a numbered sequence: the still alone
            add(p);
            continue;
        }
        const QString dir = QFileInfo(p).absolutePath();
        if (out.contains(MediaLibrary::clean(dir))) continue;   // another frame of it was picked
        add(dir);
        // The folder clip opens every frame in it: say when there is more than this sequence.
        int frames = 0;
        const auto& sufs = frame_suffixes();
        for (const QFileInfo& f : QDir(dir).entryInfoList(QDir::Files)) {
            const std::string s = f.suffix().toLower().prepend('.').toStdString();
            frames += std::find(sufs.begin(), sufs.end(), s) != sufs.end() ? 1 : 0;
        }
        if (notes)
            *notes << (frames > int(seq.size())
                           ? QStringLiteral("%1: a sequence of %2 frames, imported as its folder, which holds %3 other frame(s) "
                                            "that open with it")
                                 .arg(QDir::toNativeSeparators(dir)).arg(seq.size()).arg(frames - int(seq.size()))
                           : QStringLiteral("%1: a sequence of %2 frames, imported as one clip")
                                 .arg(QDir::toNativeSeparators(dir)).arg(seq.size()));
    }
    return out;
}

void MediaPanel::dragEnterEvent(QDragEnterEvent* e) {
    // Files from the computer are imported here; a clip of the panel's own is not re-imported.
    if (e->mimeData()->hasFormat(ClipList::kMime) || !e->mimeData()->hasUrls()) return;
    const auto urls = e->mimeData()->urls();
    if (std::any_of(urls.begin(), urls.end(), [](const QUrl& u) { return u.isLocalFile(); })) e->acceptProposedAction();
}

void MediaPanel::dropEvent(QDropEvent* e) {
    QStringList paths;
    for (const auto& u : e->mimeData()->urls())
        if (u.isLocalFile()) paths << u.toLocalFile();
    if (paths.isEmpty()) return;
    e->acceptProposedAction();
    if (imported) imported(paths);
}

}  // namespace rudra::app
