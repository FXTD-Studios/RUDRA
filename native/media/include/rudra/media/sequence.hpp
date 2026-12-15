#pragma once
// Open a shot by path: a folder of frames, or a video file. Port of
// ui/sequence.py (Sequence.open, natural_key, describe, _probe, _extract): the
// same frame suffixes, the same natural order (frame_2 before frame_10), the
// same messages. A video is counted by its packets and read a frame at a time
// by seeking (ffmpeg -accurate_seek -ss), each frame kept as a PNG in the
// Studio's cache folder, so a movie scrubs like a folder.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "rudra/platform/result.hpp"
#include "rudra/media/video_probe.hpp"

namespace rudra {

struct FrameSequence {
    std::filesystem::path path;
    std::string kind = "frames";                  // "frames" or "video"
    std::vector<std::filesystem::path> frames;    // a folder's frames; for a video, each frame's cache file
    std::optional<double> fps;                    // a video's rate (describe()'s "fps"); none for frames
    std::filesystem::path cache;                  // a video's frame cache folder
    std::optional<VideoStreamInfo> stream;         // reported tags, not a guessed source curve
    // 11 Dec 2026 (audit C3): each frame's own time in seconds from the start the input's -ss counts from, in display
    // order (from the packets' timestamps); empty when the packets carry none (then index / fps, as before).
    std::vector<double> frame_times;
    bool variable_rate = false;                    // the timestamps are not evenly spaced (phones, screen recordings)
    int count() const noexcept { return static_cast<int>(frames.size()); }
    std::string name_of(int index) const;         // the file's name, or "<stem>_000001" for a video
};

// frame_bytes' file: a folder's frame as it is, a video's frame extracted into
// the cache on first use ("ffmpeg could not read frame N: ..." as the Python).
Result<std::filesystem::path> sequence_frame_file(const FrameSequence& seq, int index);
// The same for a path that may be a video frame's cache file not yet written:
// frames that come from open_sequence know their video; a plain file is itself.
Result<std::filesystem::path> ensure_frame_file(const std::filesystem::path& frame);

// 11 Dec 2026 (audit C2): the ffmpeg scale options that turn a video's Y'CbCr into RGB through its own matrix and
// range, so a movie without colour tags is read as the rest of the app reads it (BT.709 at 720 lines and up, BT.601
// below; limited range unless the format is full-range) instead of by ffmpeg's default (BT.601 at any size). "" for
// RGB formats. Every path that decodes a movie to RGB for the picture uses it: the per-frame path and playback.
std::string video_rgb_scale_options(const std::optional<VideoStreamInfo>& stream);

// Sequence.open(raw): strips blanks and quotes, expands ~.
Result<FrameSequence> open_sequence(const std::string& raw);

// natural_key ordering: digit runs compare as numbers, the rest case-folded.
bool natural_less(const std::string& a, const std::string& b);

const std::vector<std::string>& frame_suffixes();   // sorted, as the Python prints them

// The numbered sequence a frame belongs to (1.3.2, File > Import image sequence): the files beside it whose names
// differ from its own only in their last run of digits (SH010.0998.exr ... SH010.1002.exr, any padding), with its
// extension, in frame-number order. A name without digits is a sequence of one.
std::vector<std::filesystem::path> numbered_sequence_of(const std::filesystem::path& frame);

// 29 Nov 2026 (user feedback: "make it easier, like Nuke"): a numbered sequence as a Nuke Read sees it, found from
// any one of its frames (numbered_sequence_of's grouping). `frames` has one entry per frame number from first to
// last; a number with no file holds the nearest frame there is (the earlier one on a tie), as Read's "nearest frame"
// does, and is listed in `missing`. Numbers that are spread too thinly to be frame numbers (dates, takes) are not
// filled: `frames` is then `files` and nothing is missing. Names that differ in a number but are not frames
// (png8_rgb.png and png16_rgb.png) are each a still: a sequence's numbers are padded to one width of 2 digits or more,
// or there are 3 or more that fill at least half of their range.
struct NumberedSequence {
    std::vector<std::filesystem::path> files;    // the files there are, in frame-number order
    std::vector<std::filesystem::path> frames;   // first..last, a missing number holding the nearest file
    long long first = 0, last = 0;               // the frame numbers; 0 and 0 for a name without digits
    std::vector<long long> missing;              // the numbers in first..last with no file
    std::string pattern;                         // "SH010.####.exr" (the first file's padding); a still's own name
    bool numbered() const noexcept { return files.size() > 1; }
};
// `asked` (File > Import image sequence: the user says it is one): any two or more numbered siblings are a sequence.
NumberedSequence numbered_sequence(const std::filesystem::path& frame, bool asked = false);
// Every sequence (and every still that is not one) among a folder's frames, in the natural order of their first
// files: a folder holding SH010.####.exr and SH020.####.exr is two shots, as it is two Reads in Nuke.
std::vector<NumberedSequence> numbered_sequences_in(const std::filesystem::path& folder);
// "1004, 1010-1012, 1040" (at most `max_ranges` ranges, then "and N more").
std::string missing_frames_text(const std::vector<long long>& missing, std::size_t max_ranges = 6);
const std::vector<std::string>& video_suffixes();

}  // namespace rudra
