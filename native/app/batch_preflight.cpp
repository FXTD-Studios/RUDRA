#include "batch_preflight.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QStorageInfo>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>

#include "batch_queue.hpp"
#include "genfill_job.hpp"
#include "paths.hpp"
#include "rudra/core/source_curve.hpp"
#include "rudra/media/still_metadata.hpp"
#include "rudra/media/sequence.hpp"

namespace fs = std::filesystem;

namespace rudra::app {

namespace {
QString display_words(const QString& d) {
    if (d == "srgb") return QStringLiteral("sRGB");
    if (d == "gamma22") return QStringLiteral("gamma 2.2");
    return QStringLiteral("BT.1886");
}
}  // namespace

double batch_item_need_bytes(const BatchPreflightItem& it) {
    if (it.frames < 0 || it.width <= 0 || it.height <= 0) return -1.0;
    const double px = double(it.frames) * it.width * it.height;
    return px * it.bytes_per_pixel * 1.1 +
           (it.ai_fill ? px * (kGenFillBytesPerPixel + it.master_layer_bytes_per_pixel) * 1.1 + 0.5 * 1024.0 * 1024.0 * 1024.0 : 0.0);
}

BatchPreflight batch_preflight(const std::vector<BatchPreflightItem>& items, const std::vector<BatchPreflightDrive>& drives,
                               int gpu_util_pct, double sec_per_frame) {
    constexpr double GiB = 1024.0 * 1024.0 * 1024.0;
    const double spf = sec_per_frame > 0 ? sec_per_frame : kBatchMasterSecPerFrame;
    BatchPreflight p;
    p.jobs = int(items.size());
    std::map<QString, double> need;   // bytes per drive
    QStringList unknown, taken, as_still;
    bool any_fill = false;
    for (const auto& it : items) {
        if (it.unsupported_range)
            p.issues.push_back({"range", true, QStringLiteral("%1 needs the full shot for an analytic movie. "
                                                             "Clear the frame range or choose an EXR sequence.").arg(it.title)});
        if (it.missing_source)
            p.issues.push_back({"missing", false, QStringLiteral("%1: a source file is missing; it will fail on its own.").arg(it.title)});
        if (it.name_taken) taken << it.name;
        if (it.movie_as_still) as_still << it.title;
        if (!it.suggested_display.isEmpty() && !it.source_display.isEmpty() && it.suggested_display != it.source_display)
            p.issues.push_back({"display", false,
                                QStringLiteral("%1: Source display is %2, its tags suggest %3.")
                                    .arg(it.title, display_words(it.source_display), display_words(it.suggested_display))});
        if (it.frames < 0) {
            unknown << it.title;
            continue;
        }
        p.frames += it.frames;
        p.minutes += it.frames * spf / 60.0 + (it.ai_fill ? 2.0 + it.frames * kGenFillSecPerFrame / 60.0 : 0.0);
        any_fill = any_fill || it.ai_fill;
        if (it.width <= 0 || it.height <= 0) {
            unknown << it.title;
            continue;
        }
        need[it.drive] += batch_item_need_bytes(it);
    }
    for (const auto& [drive, bytes] : need) {
        p.need_gb += bytes / GiB;
        const auto d = std::find_if(drives.begin(), drives.end(), [&](const BatchPreflightDrive& x) { return x.drive == drive; });
        if (d != drives.end() && d->free_bytes >= 0 && double(d->free_bytes) < bytes)
            p.issues.push_back({"disk", true,
                                QStringLiteral("%1 has %2 GB free; the queue writes about %3 GB there. Free some space or "
                                               "render to another drive.")
                                    .arg(QDir::toNativeSeparators(drive))
                                    .arg(double(d->free_bytes) / GiB, 0, 'f', 1)
                                    .arg(bytes / GiB, 0, 'f', 1)});
    }
    if (!as_still.isEmpty()) {   // 1.5: said before the run, not only on each row
        QStringList shown = as_still.mid(0, 5);
        if (as_still.size() > 5) shown << QStringLiteral("and %1 more").arg(as_still.size() - 5);
        p.issues.push_back({"still", false,
                            QStringLiteral("%1 shot(s) are single stills and will render as individual images (%2).")
                                .arg(as_still.size())
                                .arg(shown.join(QStringLiteral(", ")))});
    }
    if (!taken.isEmpty())
        p.issues.push_back({"name", false,
                            QStringLiteral("Already in the render folder: %1. These render beside them as _2, _3 ...")
                                .arg(taken.join(QStringLiteral(", ")))});
    if (gpu_util_pct >= kBatchGpuBusyPct)
        p.issues.push_back({"gpu", false,
                            QStringLiteral("The GPU is %1 % busy with another program: the queue%2 will be several times slower.")
                                .arg(gpu_util_pct)
                                .arg(any_fill ? QStringLiteral(" and its AI fills") : QString())});
    if (!unknown.isEmpty())
        p.issues.push_back({"unknown", false,
                            QStringLiteral("Not measured (not in the time or disk total): %1.").arg(unknown.join(QStringLiteral(", ")))});
    std::stable_sort(p.issues.begin(), p.issues.end(),
                     [](const BatchPreflightIssue& a, const BatchPreflightIssue& b) { return a.blocking && !b.blocking; });
    p.ok = std::none_of(p.issues.begin(), p.issues.end(), [](const BatchPreflightIssue& i) { return i.blocking; });
    p.summary = QStringLiteral("%1 shot(s), %2 frame(s), about %3 min, about %4 GB")
                    .arg(p.jobs)
                    .arg(p.frames)
                    .arg(std::lround(p.minutes))
                    .arg(p.need_gb, 0, 'f', 1);
    return p;
}

QString batch_preflight_text(const BatchPreflight& p) {
    QStringList lines{p.summary};
    for (const auto& i : p.issues) lines << (i.blocking ? QStringLiteral("✖ ") : QStringLiteral("• ")) + i.text;
    return lines.join(QLatin1Char('\n'));
}

double batch_output_bytes_per_pixel(const BatchJob& j) {
    const DeliverChoice c = batch_effective(j);
    if (c.output == "movie") {
        // The EXR masters a movie keeps (keep_exr), for every codec (PR #109 review: only 422 HQ counted them).
        const double masters = c.keep_exr ? (c.image == "exr16" ? 6.0 : 12.0) * 0.7 : 0.0;
        if (c.codec == "hevc10") return 0.06 + masters;
        if (c.codec == "ffv1rgb16" || c.codec == "rgb16mov") return 6.0 + masters;
        if (c.dnx()) return (c.codec == "dnxhr_444" ? 1.4 : 0.8) + masters;
        if (c.codec == "prores4444xq") return 1.4 + masters;
        if (c.codec == "prores4444") return 0.95 + masters;
        return 0.65 + masters;   // 422 HQ
    }
    if (c.dpx()) return c.image == "dpx10" ? 4.0 : 6.0;
    if (c.image == "tiff16") return 10.0;   // allow for RGBA and compression overhead
    const double raw = c.image == "exr16" ? 6.0 : 12.0;   // RGB half / float
    return c.exr_compression == "none" ? raw : raw * 0.7;   // ZIP on film grain saves about a third
}

void batch_preflight_gather(const std::vector<const BatchJob*>& jobs, std::vector<BatchPreflightItem>* items,
                            std::vector<BatchPreflightDrive>* drives) {
    std::error_code ec;
    for (const BatchJob* j : jobs) {
        BatchPreflightItem it;
        it.title = j->shot.title;
        QString name = batch_clean_name(j->name);
        if (name.isEmpty()) name = batch_clean_name(j->shot.title);
        if (name.isEmpty()) name = QStringLiteral("master");
        it.name = name;
        const QString dir = j->render_dir.trimmed();
        QString probe = dir;   // the nearest folder that is there, for its drive
        while (!probe.isEmpty() && !QFileInfo(probe).isDir()) {
            const QString up = QFileInfo(probe).absolutePath();
            if (up == probe) break;
            probe = up;
        }
        const QStorageInfo si(probe.isEmpty() ? QDir::currentPath() : probe);
        it.drive = si.rootPath();
        if (std::none_of(drives->begin(), drives->end(), [&](const BatchPreflightDrive& d) { return d.drive == it.drive; }))
            drives->push_back({it.drive, si.isValid() ? si.bytesAvailable() : -1});
        it.name_taken = !dir.isEmpty() && QFileInfo::exists(QDir(dir).filePath(name));
        for (const auto& s : j->shot.sources)
            if (!fs::exists(s, ec)) it.missing_source = true;
        const DeliverChoice c = batch_effective(*j);
        it.ai_fill = c.ai_fill;
        if (c.ai_fill && c.ai.keep_master_layer && c.gamut != "ap0")   // 1.5: a second RGB in each filled frame
            it.master_layer_bytes_per_pixel = (c.image == "exr16" ? 6.0 : 12.0) * 0.7;
        it.movie_as_still = j->choice.output == "movie" && c.output != "movie";
        it.bytes_per_pixel = batch_output_bytes_per_pixel(*j);
        it.source_display = j->source_display.isEmpty() ? QStringLiteral("bt1886") : j->source_display;
        if (j->shot.kind == "movie") {
            it.unsupported_range = j->analytic && c.output == "movie" && j->first >= 0;
            if (c.output == "still") it.frames = 1;
            else if (j->first >= 0 && j->last >= j->first) it.frames = j->last - j->first + 1;
            if (j->analytic && !it.missing_source && !j->shot.sources.empty()) {
                // Count packets as playback does. A check must not decode the whole movie.
                if (auto seq = open_sequence(from_path(j->shot.sources.front()).toStdString()); seq && seq->stream) {
                    it.width = seq->stream->width;
                    it.height = seq->stream->height;
                    if (it.frames < 0) it.frames = seq->count();
                }
            }
        } else {
            it.frames = c.output == "still" ? 1 : int(j->shot.sources.size());
            if (!j->shot.sources.empty() && !it.missing_source) {
                const QSize sz = QImageReader(from_path(j->shot.sources.front())).size();
                if (sz.isValid()) it.width = sz.width(), it.height = sz.height();
                // The display the first frame's colour tag points to (PR #109 review: it was never filled in). Only a
                // tag that names the transfer counts: sRGB says srgb; an untagged or video frame suggests nothing.
                QFile f(from_path(j->shot.sources.front()));
                if (f.size() <= (qint64(64) << 20) && f.open(QIODevice::ReadOnly)) {
                    const QByteArray bytes = f.readAll();
                    const StillColour col = read_still_colour(std::span<const std::uint8_t>(
                        reinterpret_cast<const std::uint8_t*>(bytes.constData()), std::size_t(bytes.size())));
                    if (col.tagged) {
                        const auto sug = suggest_source_curve(false, {}, col.tag, col.profile, col.cicp_transfer);
                        if (!sug.hdr && sug.curve == SourceCurve::Clip) it.suggested_display = QStringLiteral("srgb");
                    }
                }
            }
        }
        if (it.width > 0 && !c.ai_fill) {   // Output size (core/resample.hpp); the source's own while the AI fill is on
            const double k = c.size == "2x" ? 2.0 : c.size == "uhd" ? 3840.0 / it.width : c.size == "hd" ? 1920.0 / it.width : 1.0;
            it.width = int(std::lround(it.width * k));
            it.height = int(std::lround(it.height * k));
        }
        items->push_back(it);
    }
}

}  // namespace rudra::app
