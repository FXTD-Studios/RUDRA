#pragma once
// The smart bins on import (1.2.6, 18 Nov 2026, user feedback: "smart bins, what are they for? they
// do nothing"). They were set only when a clip had been opened and measured, so a fresh import left
// them empty. Each imported clip is now looked at in the background: a still once, a folder of
// frames and a movie at three places (10 %, 50 %, 90 %), and the share of its pixels that are
// clipped (max(R, G, B) code 254 or more) or crushed (code 1 or less, black bars left out) decides
// the bins. A movie gets its thumbnail from the same frames.

#include <QImage>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

namespace rudra::app {

// A clip is in "Clipped highlights" from this share of clipped pixels in its worst frame, and in
// "Crushed shadows" from this share of crushed ones (letterbox bars are not counted).
inline constexpr double kScanClippedPct = 0.05;
inline constexpr double kScanCrushedPct = 0.5;

struct FrameCodes {
    double clipped_pct = 0.0, crushed_pct = 0.0;
};
// One 8-bit frame's shares. Rows and columns that are black all along (bars) are left out of the crushed count.
FrameCodes frame_codes(const QImage& frame);

struct MediaScan {
    QString path;
    bool ok = false;
    double clipped_pct = 0.0, crushed_pct = 0.0;   // the worst frame's
    int frames = 0;                                 // frames looked at
    QImage thumb;                                   // the middle frame, small
    QString info;                                   // "1920×1080"
    QString length;                                 // 1.5: "0:04" (a movie), "97 f" (a sequence), "" (a still)
    // 1.5 (4 Dec 2026): what a bin's columns show (MediaClip::meta): fps, frames, codec, pix_fmt, bits, primaries,
    // transfer, matrix, range, timecode, reel, format, first/last frame of a sequence.
    QJsonObject meta;
    std::vector<QImage> strip;                      // 1.5: 8 small frames across the clip, for scrubbing on hover
    QString error;
};
// 1.5: a movie's stream as ffprobe tells it (fps, frames, codec, bits, colour tags, timecode, reel); {} when it cannot.
QJsonObject probe_movie_meta(const QString& path, const QString& ffprobe = QStringLiteral("ffprobe"));

// Blocking (run it off the UI thread): a still, a folder of frames or a movie (through ffprobe and
// ffmpeg, found on the PATH or given).
MediaScan scan_media_file(const QString& path, const QString& ffmpeg = QStringLiteral("ffmpeg"),
                          const QString& ffprobe = QStringLiteral("ffprobe"),
                          std::function<bool()> before_seek = {});

}  // namespace rudra::app
