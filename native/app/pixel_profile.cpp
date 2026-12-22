#include "pixel_profile.hpp"
#include <algorithm>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QTableWidget>
#include <QVBoxLayout>

namespace rudra::app {
namespace {
constexpr int max_spots = 512;
constexpr int max_bytes = 256 * 1024;
bool valid_capture(const QByteArray& id) {
    return id.size() == 64 && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}
QString key(const QString& name) {
    return "deadPixels/profiles/" + QString::fromLatin1(QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha256).toHex());
}
bool inside(const QSize& size, int x, int y) {
    return x >= 0 && y >= 0 && x < size.width() && y < size.height();
}
}  // namespace

PixelSamples inspect_pixel_samples(const std::vector<QByteArray>& frames, int width, int height) {
    if (frames.size() < 3 || width < 7 || height < 7) return {};
    bool dark = frames.size() >= 8;
    QCryptographicHash identity(QCryptographicHash::Sha256);
    // Use the same endpoints on short and extended scans. No paths or images are saved.
    identity.addData(frames.front());
    identity.addData(frames.back());
    for (const auto& frame : frames) {
        if (frame.size() != qint64(width) * height * 3) return {};
        const auto* data = reinterpret_cast<const unsigned char*>(frame.constData());
        qsizetype bright = 0;
        for (qsizetype i = 0; i < frame.size(); i += 3)
            bright += std::max({data[i], data[i+1], data[i+2]}) > 32;
        if (bright * 100 > frame.size() / 3) dark = false;
    }
    return {identity.result().toHex(), dark};
}

int PixelProfile::record(const std::vector<DeadPixel>& observations, const QByteArray& capture, bool dark) {
    if (!valid_capture(capture)) return 0;
    int changes = 0;
    for (const auto& p : observations) {
        if (!inside(size, p.x, p.y) || p.by_hand || p.frames < 3 ||
            (dark && (p.kind == DeadPixelKind::Dead || p.frames < 8))) continue;
        auto it = std::find_if(spots.begin(), spots.end(), [&](const CameraSpot& s) {
            return s.pixel.x == p.x && s.pixel.y == p.y;
        });
        if (it == spots.end()) {
            if (spots.size() >= max_spots) continue;
            spots.push_back({p, capture, false, dark});
            ++changes;
        } else if (it->pixel.kind == p.kind) {
            const bool calibrated = dark && !it->calibrated;
            const bool repeated = it->first != capture && !it->repeated;
            if (calibrated || repeated) {
                it->calibrated |= calibrated;
                it->repeated |= repeated;
                // Keep only the extent supported by both observations.
                it->pixel.mask = (it->pixel.mask & p.mask) | kDeadPixelCentre;
                ++changes;
            }
        }
    }
    return changes;
}

QByteArray PixelProfile::encode() const {
    QJsonArray rows;
    for (const auto& s : spots) {
        rows.append(QJsonObject{{"x", s.pixel.x}, {"y", s.pixel.y}, {"kind", int(s.pixel.kind)},
                                {"mask", QString::number(s.pixel.mask, 16)}, {"first", QString::fromLatin1(s.first)},
                                {"repeated", s.repeated}, {"dark", s.calibrated}});
    }
    return QJsonDocument(QJsonObject{{"schema", "rudra.camera-pixels.v1"}, {"name", name},
        {"width", size.width()}, {"height", size.height()}, {"spots", rows}}).toJson(QJsonDocument::Compact);
}

std::optional<PixelProfile> PixelProfile::decode(const QByteArray& data) {
    if (data.size() > max_bytes) return {};
    const auto obj = QJsonDocument::fromJson(data).object();
    PixelProfile p;
    p.name = obj["name"].toString().trimmed();
    p.size = QSize(obj["width"].toInt(), obj["height"].toInt());
    if (obj["schema"].toString() != "rudra.camera-pixels.v1" || p.name.isEmpty() || p.name.size() > 80 ||
        p.name.contains(QRegularExpression("[\\x00-\\x1f]")) || p.size.width() < 7 || p.size.height() < 7 ||
        p.size.width() > 65536 || p.size.height() > 65536 || !obj["spots"].isArray()) return {};
    const auto rows = obj["spots"].toArray();
    if (rows.size() > max_spots) return {};
    for (const auto& item : rows) {
        const auto row = item.toObject();
        CameraSpot spot;
        auto& d = spot.pixel;
        d.x = row["x"].toInt(-1);
        d.y = row["y"].toInt(-1);
        const int k = row["kind"].toInt(-1);
        bool ok = false;
        d.mask = row["mask"].toString().toULongLong(&ok, 16);
        spot.first = row["first"].toString().toLatin1();
        spot.repeated = row["repeated"].toBool();
        spot.calibrated = row["dark"].toBool();
        if (!inside(p.size, d.x, d.y) || k < 0 || k > 2 || !ok || !(d.mask & kDeadPixelCentre) ||
            (d.mask & ~kDeadPixelMaskAll) || !valid_capture(spot.first) || !row["dark"].isBool() ||
            !row["repeated"].isBool() || (spot.calibrated && k == int(DeadPixelKind::Dead)) ||
            std::any_of(p.spots.begin(), p.spots.end(), [&](const CameraSpot& s) {
                return s.pixel.x == d.x && s.pixel.y == d.y;
            })) return {};
        d.kind = DeadPixelKind(k);
        d.doubt = DeadPixelDoubt::Review;
        p.spots.push_back(spot);
    }
    return p;
}

std::vector<DeadPixel> review_pixel_profiles(QWidget* parent, QSize size, const PixelSamples& samples,
                                            const std::vector<DeadPixel>& chosen, bool fixed) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Camera pixel profiles");
    dialog.resize(570, 440);
    auto* layout = new QVBoxLayout(&dialog);
    auto* help = new QLabel(QStringLiteral("Use only recordings from the same camera, crop and orientation (%1 × %2). "
        "Record checked detections on two different clips, or calibrate with a lens-cap recording. "
        "Review a profile on each shot before using it.").arg(size.width()).arg(size.height()));
    help->setWordWrap(true);
    layout->addWidget(help);
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    auto* list = new QComboBox;
    list->setObjectName("cameraProfileList");
    row->addWidget(list, 1);
    auto button = [](QHBoxLayout* bar, const QString& text, const QString& id) {
        auto* b = new QPushButton(text);
        b->setObjectName(id);
        b->setAutoDefault(false);
        bar->addWidget(b);
        return b;
    };
    auto* create = button(row, "New", "cameraProfileNew");
    auto* load = button(row, "Import", "cameraProfileImport");
    auto* save = button(row, "Export", "cameraProfileExport");
    auto* remove = button(row, "Delete", "cameraProfileDelete");
    auto* table = new QTableWidget(0, 3);
    table->setObjectName("cameraProfileSpots");
    table->setHorizontalHeaderLabels({"Position", "Type", "Evidence"});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(table, 1);
    auto* note = new QLabel;
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* bar = new QHBoxLayout;
    layout->addLayout(bar);
    auto* add = button(bar, "Record checked", "cameraProfileRecord");
    auto* dark = button(bar, "Calibrate dark clip", "cameraProfileDark");
    dark->setToolTip("Needs at least eight dark samples with the lens covered. Check the hot or stuck spots first.");
    auto* use = button(bar, "Review on shot", "cameraProfileUse");
    auto* close = button(bar, "Close", "cameraProfileClose");
    QSettings settings;
    settings.beginGroup("deadPixels/profiles");
    const auto keys = settings.childKeys();
    settings.endGroup();
    for (const auto& id : keys) {
        const auto p = PixelProfile::decode(settings.value("deadPixels/profiles/" + id).toByteArray());
        if (p && p->size == size) list->addItem(p->name);
    }
    PixelProfile profile;
    auto refresh = [&] {
        const auto current = PixelProfile::decode(settings.value(key(list->currentText())).toByteArray());
        profile = current.value_or(PixelProfile{});
        const bool valid = current && profile.size == size;
        save->setEnabled(valid);
        remove->setEnabled(valid);
        add->setEnabled(valid && !chosen.empty() && !samples.capture.isEmpty() && !samples.dark);
        dark->setEnabled(valid && samples.dark && !chosen.empty());
        table->setRowCount(int(profile.spots.size()));
        int ready = 0;
        for (int i = 0; i < int(profile.spots.size()); ++i) {
            const auto& s = profile.spots[std::size_t(i)];
            ready += s.confirmed();
            table->setItem(i, 0, new QTableWidgetItem(QStringLiteral("%1, %2").arg(s.pixel.x).arg(s.pixel.y)));
            table->setItem(i, 1, new QTableWidgetItem(QString::fromLatin1(dead_pixel_kind_name(s.pixel.kind))));
            table->setItem(i, 2, new QTableWidgetItem(s.calibrated ? "Dark calibration" : s.repeated ? "Multiple clips" : "One clip"));
        }
        use->setEnabled(valid && ready && !fixed);
        note->setText(!valid ? QStringLiteral("Create or import a profile for this resolution.")
                      : fixed ? QStringLiteral("Undo the active fix before reviewing another selection.")
                      : QStringLiteral("%1 confirmed. Only checked detections count. Manually added spots are excluded.").arg(ready));
    };
    auto store = [&](const PixelProfile& p) {
        const auto bytes = p.encode();
        if (!PixelProfile::decode(bytes)) { note->setText("Invalid profile or name."); return false; }
        settings.setValue(key(p.name), bytes);
        settings.sync();
        if (settings.status() != QSettings::NoError) { note->setText("Cannot save the profile."); return false; }
        if (list->findText(p.name) < 0) list->addItem(p.name);
        list->setCurrentText(p.name);
        refresh();
        return true;
    };
    QObject::connect(list, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(create, &QPushButton::clicked, &dialog, [&] {
        const auto name = QInputDialog::getText(&dialog, "New profile", "Camera and recording mode").trimmed();
        if (name.isEmpty()) return;
        if (settings.contains(key(name))) { note->setText("That name already exists."); return; }
        store({name, size, {}});
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        if (QMessageBox::question(&dialog, "Delete camera profile", "Delete this local profile? Shot fixes will be kept.",
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        settings.remove(key(profile.name));
        list->removeItem(list->currentIndex());
        refresh();
    });
    QObject::connect(load, &QPushButton::clicked, &dialog, [&] {
        QFile file(QFileDialog::getOpenFileName(&dialog, "Import pixel profile", {}, "Pixel profile (*.json)"));
        if (file.fileName().isEmpty()) return;
        const auto p = file.open(QIODevice::ReadOnly) ? PixelProfile::decode(file.read(max_bytes + 1)) : std::nullopt;
        if (!p || p->size != size) { note->setText("Invalid profile or different resolution."); return; }
        if (settings.contains(key(p->name))) { note->setText("A profile with that name already exists."); return; }
        store(*p);
    });
    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        QSaveFile file(QFileDialog::getSaveFileName(&dialog, "Export pixel profile", "camera-pixels.json", "Pixel profile (*.json)"));
        if (file.fileName().isEmpty()) return;
        const auto data = profile.encode();
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
            note->setText("The profile could not be exported.");
    });
    auto record = [&](bool calibration) {
        if (calibration && QMessageBox::question(&dialog, "Dark calibration",
                "Was the lens covered for the entire recording? Only checked hot and stuck pixels will be stored.",
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        auto updated = profile;
        if (!updated.record(chosen, samples.capture, calibration)) {
            note->setText("No new evidence. Check a detected spot or choose a different recording.");
            return;
        }
        store(updated);
    };
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] { record(false); });
    QObject::connect(dark, &QPushButton::clicked, &dialog, [&] { record(true); });
    QObject::connect(use, &QPushButton::clicked, &dialog, &QDialog::accept);
    refresh();
    std::vector<DeadPixel> result;
    if (dialog.exec() == QDialog::Accepted && !fixed)
        for (const auto& s : profile.spots)
            if (s.confirmed()) result.push_back(s.pixel);
    return result;
}
}  // namespace rudra::app
