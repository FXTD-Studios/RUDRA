#pragma once
// Video mastering and the spool frame (Phase 4, step 4): rudra/video.py
// convert_video between the predictor and the encoder. Each HDR frame goes
// through encode_master for the delivery format, is checked finite, gives its
// MaxCLL and frame average, and becomes the 16-bit spool frame: code values
// rounded to 16 bits, BGR for the PNG writer, the decoded alpha appended.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <utility>

#include "rudra/core/image.hpp"
#include "rudra/core/measure.hpp"
#include "rudra/platform/result.hpp"

namespace rudra {

struct VideoFrameLight {
    double max_cll = 0;         // float(maxrgb.max()), nits
    double frame_average = 0;   // float(maxrgb.mean()), nits
};

struct SpoolFrame {
    int width = 0, height = 0, channels = 3;
    std::vector<std::uint16_t> packed;   // height x width x channels, BGR(A)
    VideoFrameLight light;
    std::optional<FrameStats> stats;   // analyze_frame of the mastered nits, when asked for
};

// Pack encoded planes and their corresponding display light.
Result<SpoolFrame> pack_video_frame(std::pair<PlanarBuffer, PlanarBuffer> encoded, int index,
                                    const std::string& format, std::span<const std::uint16_t> alpha,
                                    bool analyze, bool dither);

// `hdr` in the network convention (1.0 = 10 000 nits). `alpha` is the decoded
// frame (height x width x 4, RGBA) when the source carries alpha; its fourth
// channel is appended as it was decoded. "Invalid HDR pixels at frame N" and
// "Invalid PQ pixels at frame N" as the Python says them.
// `analyze`: also the frame's MaxRGB statistics (the dynamic HDR metadata).
Result<SpoolFrame> master_video_frame(const NetworkLinearImage& hdr, int index, const std::string& format,
                                      double peak_nits, std::optional<double> knee_nits,
                                      std::span<const std::uint16_t> alpha = {}, bool analyze = false,
                                      bool dither = false);
// `dither` (1.5 Step 15, clean skies): a Y'CbCr delivery (10-bit) gets the triangular dither of one output Y' code
// (core/clean_skies.hpp dither_code_planes, seeded by `index`) before the 16-bit spool; RGB16 deliveries none.

// The encoder's ceilings: math.ceil of the largest MaxCLL and frame average.
struct LightCeilings {
    int max_cll = 0, max_fall = 0;
};
LightCeilings light_ceilings(std::span<const VideoFrameLight> frames);

// The spool's frame name: f'{index:08d}.png'.
std::string spool_frame_name(int index);

// shutil.disk_usage(path).free < frame_bytes * 2 + 64 MiB.
bool spool_space_low(const std::filesystem::path& dir, std::uint64_t frame_bytes);

}  // namespace rudra
