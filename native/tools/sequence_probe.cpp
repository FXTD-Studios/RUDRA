// Development probe for the G03 fixtures. Output RGB48 and the matching FFmpeg arguments.
#include "rudra/deliver/sequence_encode.hpp"
#include "rudra/deliver/video_encode.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    using namespace rudra;
    if (argc != 4 || (std::string(argv[2]) != "hdr10" && std::string(argv[2]) != "hlg")) {
        std::cerr << "sequence_probe INPUT_FOLDER hdr10|hlg NEW_RGB48_FILE\n";
        return 2;
    }
    const auto paths = list_linear_frames(argv[1]);
    if (!paths || paths->empty() || std::filesystem::exists(argv[3])) return 2;
    const auto* target = find_sequence_target(argv[2]);
    if (!target) return 2;
    // Mirror rudra-native main(), which overrides the library mastering display.
    if (!set_mastering_display_primaries("p3d65")) return 2;
    SequenceEncodeOptions options;
    std::ofstream output(argv[3], std::ios::binary);
    if (!output) return 2;
    int width = 0, height = 0;
    std::vector<FrameStats> stats;
    for (const auto& path : *paths) {
        auto input = load_linear_frame(path, 1.);
        if (!input) return 3;
        auto frame = deliver_master_frame(std::move(*input), options.source, options.peak_nits, options.peak_fit);
        if (!frame) return 3;
        if (!stats.empty() && (frame->width() != width || frame->height() != height)) return 3;
        width = frame->width();
        height = frame->height();
        stats.push_back(analyze_frame(*frame, int(stats.size())));
        auto pixels = encode_sequence_frame(*frame, *target, options.peak_nits, Primaries::Rec2020,
                                            false, options.peak_fit);
        if (!pixels) return 3;
        output.write(reinterpret_cast<const char*>(pixels->data()), std::streamsize(pixels->size()*2));
        if (!output) return 4;
    }
    output.close();
    if (!output) return 4;
    const auto md = maxcll_maxfall(stats);
    const auto args = sequence_encode_command(*target, width, height, options.fps, options.peak_nits,
        md.maxcll, md.maxfall, options.min_nits, "probe.mp4", ffmpeg_supports("muxer", "mov", "write_colr"), false);
    for (const auto& arg : args) std::cout << arg << '\n';
    return 0;
}
