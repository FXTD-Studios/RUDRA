#include "genfill_swap.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

namespace rudra::app {

GenFillSwap genfill_replace_in_master(const QString& master_dir, const QString& fill_dir) {
    GenFillSwap r;
    const QDir master(master_dir), fill(fill_dir);
    if (!master.exists() || !fill.exists()) {
        r.error = QStringLiteral("the master or the fill folder is missing");
        return r;
    }
    const QStringList names = fill.entryList({QStringLiteral("*.exr")}, QDir::Files, QDir::Name);
    QString base = QDir::cleanPath(master.absolutePath()) + QStringLiteral("_before_aifill");
    r.backup = base;
    for (int k = 2; QFileInfo::exists(r.backup) && k < 1000; ++k) r.backup = base + QStringLiteral("_") + QString::number(k);
    bool made = false;
    for (const QString& n : names) {
        const QString m = master.filePath(n), f = fill.filePath(n);
        if (!QFileInfo::exists(m)) {
            ++r.skipped;
            continue;
        }
        if (!made) {
            if (!QDir().mkpath(r.backup)) {
                r.error = QStringLiteral("could not make %1").arg(QDir::toNativeSeparators(r.backup));
                return r;
            }
            made = true;
        }
        const QString b = QDir(r.backup).filePath(n);
        if (!QFile::rename(m, b)) {
            r.error = QStringLiteral("could not move %1 aside").arg(n);
            return r;
        }
        if (!QFile::rename(f, m)) {
            QFile::rename(b, m);   // put the original back: never a frame missing
            r.error = QStringLiteral("could not move the fill of %1 into the master").arg(n);
            return r;
        }
        ++r.replaced;
    }
    if (!made) r.backup.clear();
    return r;
}

QStringList genfill_filled_frames(const QString& fill_dir, const QString& master_dir) {
    auto exrs = [](const QString& d) {
        QStringList out;
        if (d.isEmpty()) return out;
        const QDir dir(d);
        for (const QString& n : dir.entryList({QStringLiteral("*.exr")}, QDir::Files, QDir::Name)) out << dir.filePath(n);
        return out;
    };
    QStringList fill = exrs(fill_dir);
    if (!fill.isEmpty()) return fill;
    if (master_dir.isEmpty()) return {};
    const QFileInfo m(QDir::cleanPath(master_dir));
    const QStringList backups = m.dir().entryList({m.fileName() + QStringLiteral("_before_aifill*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    return backups.isEmpty() ? QStringList{} : exrs(master_dir);
}

int genfill_drop_working_exr(const QString& master_dir, const QString& fill_dir, const QStringList& frames) {
    QSet<QString> names;
    for (const QString& f : frames)
        if (f.endsWith(QStringLiteral(".exr"), Qt::CaseInsensitive)) names.insert(QFileInfo(f).fileName());
    if (names.isEmpty()) return 0;
    QStringList dirs;
    for (const QString& f : frames) dirs << QFileInfo(f).absolutePath();
    if (!master_dir.isEmpty()) {
        dirs << QDir::cleanPath(master_dir);
        const QFileInfo m(QDir::cleanPath(master_dir));
        for (const QString& b : m.dir().entryList({m.fileName() + QStringLiteral("_before_aifill*")}, QDir::Dirs | QDir::NoDotAndDotDot))
            dirs << m.dir().filePath(b);
    }
    if (!fill_dir.isEmpty()) dirs << QDir::cleanPath(fill_dir);
    dirs.removeDuplicates();
    int removed = 0;
    for (const QString& d : dirs) {
        const QDir dir(d);
        for (const QString& n : names) {
            removed += QFile::remove(dir.filePath(n)) ? 1 : 0;
            removed += QFile::remove(dir.filePath(QStringLiteral("mask/") + n)) ? 1 : 0;
        }
        dir.rmdir(QStringLiteral("mask"));   // only when empty
        if (QFileInfo(d).fileName().contains(QStringLiteral("_before_aifill")) && dir.isEmpty()) QDir().rmdir(d);
    }
    return removed;
}

}  // namespace rudra::app
