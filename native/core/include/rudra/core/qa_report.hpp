#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include "rudra/core/measure.hpp"

namespace rudra::qa {

struct ReportOptions {
    std::string primaries;
    double unit_nits = 0;
    std::string referred;
    std::optional<double> mastering_peak_nits;
    std::string source_transfer, source_primaries;
    std::optional<std::vector<int>> cuts;
    std::string render_path, first_file, last_file;
};

struct ReportFrame {
    int width = 0, height = 0;
    std::span<const float> rgb; // Interleaved linear samples in the declared encoding.
    std::optional<int> number;
    std::span<const std::uint8_t> codes;
    std::span<const std::uint8_t> pixel_class;
    std::span<const float> confidence, reconstructed;
    // A caller with a differently shaped source must flag it even if the pixel count matches.
    bool source_mismatch = false;
};

struct Declaration {
    std::optional<double> maxcll, maxfall;
    std::string referred; // Empty inherits render reference.
};

struct Report {
    std::string json, markdown, verdict;
    bool complete = false;
};

struct RenderEvidence {
    std::string path, sha256, stage;
};

class ReportMeter {
public:
    explicit ReportMeter(ReportOptions options);
    ~ReportMeter();
    void add(const ReportFrame& frame);
    // Accepted frames so far. Empty until the first measurement.
    std::optional<StaticMetadata> running_light() const;
    // Canonical mode is reserved for the cross-implementation comparison.
    Report report(const Declaration& declared = {}, bool canonical = false,
                  const RenderEvidence& evidence = {}) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rudra::qa
