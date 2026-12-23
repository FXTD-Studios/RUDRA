#pragma once
// RUDRA 2.0, T1 (12 Dec 2026): the background motion between two frames, as a homography from tracked corners. It is
// the motion model the temporal pass (T2, T3) and mask tracking (K2) share.
//
// A C++ port of Step 26d's H_feat (tools/step26d/motion_confidence.py), which calls three OpenCV functions:
//   goodFeaturesToTrack(800 corners, quality 0.005, 6 px apart)        -> good_corners()
//   calcOpticalFlowPyrLK(21 x 21 window, 4 levels), both ways, 0.5 px  -> LkPyramid, track_points()
//   findHomography(RANSAC, 1.0 px)                                     -> ransac_homography()
// Each step follows the OpenCV algorithm it replaces: its borders, tie-breaks and stopping rules, and OpenCV's own
// random sequence for RANSAC. The tracker works in floats where OpenCV works in fixed point. That is the only intended
// difference.
//
// Measured (reports/t1_motion/RESULTS.md, sections 11 and 12), on half-size luma:
// - Against OpenCV 5.1 on synthetic moves: the same corners, tracks within 0.0003 px, homographies within 0.0002 px.
// - On 26d's 60 val composites, inside the panes: 0.0588 stop of background error, against H_feat's 0.0589 in the same
//   run (T1's gate: no worse than H_feat, and at most 0.059).
// - Three block-matching homographies were tried first (core/motion_clean's vectors, then a global pre-search, then
//   Lucas-Kanade per block). None reached the gate: they lose the background on fast moves.
// The golden in tests/golden/corner_track was written by OpenCV (tools/t1_motion/make_corner_golden.py).
//
// No Qt, no OpenCV, no GPU (principle P6).
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace rudra {

// An 8-bit grey frame, borrowed: row y starts at data + y * stride.
struct Grey8 {
    const std::uint8_t* data = nullptr;
    int width = 0, height = 0;
    std::ptrdiff_t stride = 0;
};

struct CornerTrackOptions {
    // Corners: OpenCV goodFeaturesToTrack (blockSize 3, Sobel 3, no Harris).
    int max_corners = 800;
    double quality = 0.005;        // of the frame's largest corner response
    double min_distance = 6.0;     // px
    // Tracking: OpenCV calcOpticalFlowPyrLK.
    int window = 21;               // px, odd
    int max_level = 4;             // pyramid levels above the frame (fewer if a level would not exceed the window)
    int max_iterations = 30;       // per level
    double epsilon = 0.01;         // px: a step this small ends a level
    double min_eigen = 1e-4;       // OpenCV's minEigThreshold, in OpenCV's scaling
    double back_max_px = 0.5;      // a track must come back within this
    int min_points = 12;           // fewer corners or kept tracks: no homography
    // Homography: OpenCV findHomography(RANSAC).
    double ransac_px = 1.0;
    int ransac_iterations = 2000;
    double ransac_confidence = 0.995;
    int refine_iterations = 10;    // Levenberg-Marquardt on the inliers
    // Threads for tracking (0: as many as help). Points are tracked independently, so the result is the same for any
    // number.
    int workers = 0;
};

struct Point2f {
    float x = 0, y = 0;
};

// Shi-Tomasi corners, strongest first, at whole pixels.
std::vector<Point2f> good_corners(const Grey8& img, const CornerTrackOptions& o = {});

// A frame's image pyramid with its padded levels and Scharr gradients, as calcOpticalFlowPyrLK builds them.
class LkPyramid {
public:
    LkPyramid(const Grey8& img, const CornerTrackOptions& o = {});
    int levels() const { return int(levels_.size()); }   // including the frame itself

    struct Level {
        int w = 0, h = 0, pad = 0, pw = 0;   // pw: padded row length
        std::vector<float> img;               // reflect-101 padding
        std::vector<float> dx, dy;            // zero padding; Scharr, in code units per pixel
        const float* img_at(int x, int y) const { return &img[std::size_t(y + pad) * pw + (x + pad)]; }
        const float* dx_at(int x, int y) const { return &dx[std::size_t(y + pad) * pw + (x + pad)]; }
        const float* dy_at(int x, int y) const { return &dy[std::size_t(y + pad) * pw + (x + pad)]; }
    };
    const Level& level(int i) const { return levels_[std::size_t(i)]; }

private:
    std::vector<Level> levels_;
};

// Bouguet's pyramidal Lucas-Kanade: where each point of `from` is found in `to`. `ok[i]` is 0 where the point was
// lost. With `guess`, the search starts there instead of at the point itself.
void track_points(const LkPyramid& from, const LkPyramid& to, const std::vector<Point2f>& points,
                  std::vector<Point2f>& found, std::vector<std::uint8_t>& ok, const CornerTrackOptions& o = {},
                  const std::vector<Point2f>* guess = nullptr);

// T1e. Only source-frame RANSAC inliers count. A compact fit may follow a foreground object.
struct MotionSupport {
    int cells = 0;
    double share() const noexcept { return cells / 40.0; }
    bool low() const noexcept { return share() < 0.35; }
};
MotionSupport motion_support(const std::vector<Point2f>& src, const std::vector<std::uint8_t>& mask,
                             int width, int height);

struct Homography {
    std::array<double, 9> h{};      // row-major, h[8] = 1: a point of the first frame onto the second
    double inlier_share = 0;        // of the matches it was fitted to
    int matches = 0;                // matches it was fitted to
    int inliers = 0;
    std::optional<MotionSupport> support; // Only available when the source dimensions are known.
};

// RANSAC homography from matches src[i] -> dst[i], then refined on the inliers. `inlier_mask`, if given, receives
// one byte per match.
std::optional<Homography> ransac_homography(const std::vector<Point2f>& src, const std::vector<Point2f>& dst,
                                            const CornerTrackOptions& o = {},
                                            std::vector<std::uint8_t>* inlier_mask = nullptr);

// The whole of H_feat: corners of `a`, tracked into `b` and back, and the homography a -> b.
std::optional<Homography> corner_homography(const Grey8& a, const Grey8& b, const CornerTrackOptions& o = {});

std::optional<Homography> region_homography(const Grey8& a, const Grey8& b, const std::vector<float>& region);

struct ReflectionWindow;
// Follow texture inside the artist's window. Leave it untouched if the fit is unreliable.
bool track_reflection_window(const Grey8& from, const Grey8& to, ReflectionWindow& window);

}  // namespace rudra
