#pragma once
#include <QByteArray>
#include <QSize>
#include <QString>
#include <vector>
#include <optional>
#include "rudra/core/dead_pixels.hpp"

class QWidget;
namespace rudra::app {

struct CameraSpot {
    DeadPixel pixel;
    QByteArray first;
    bool repeated = false;
    bool calibrated = false;
    bool confirmed() const { return repeated || calibrated; }
};

struct PixelProfile {
    QString name;
    QSize size;
    std::vector<CameraSpot> spots;

    // Only independent captures can corroborate a coordinate. A dark capture
    // can establish hot or stuck pixels, never a black pixel on black.
    int record(const std::vector<DeadPixel>& observations, const QByteArray& capture, bool dark);
    QByteArray encode() const;
    static std::optional<PixelProfile> decode(const QByteArray& data);
};

struct PixelSamples {
    QByteArray capture;
    bool dark = false;
};
PixelSamples inspect_pixel_samples(const std::vector<QByteArray>& frames, int width, int height);

std::vector<DeadPixel> review_pixel_profiles(QWidget* parent, QSize size, const PixelSamples& samples,
                                            const std::vector<DeadPixel>& chosen, bool fixed);
}  // namespace rudra::app
