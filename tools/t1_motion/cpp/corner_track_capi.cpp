// C entry points to core's corner tracker (native/core/src/corner_track.cpp) for the T1 harness and its Python tests
// (tools/t1_motion/corner_cpp.py, through ctypes). Research tooling: not part of the product build.
#include <algorithm>
#include <cstdint>

#include "rudra/core/corner_track.hpp"

using rudra::CornerTrackOptions;
using rudra::Grey8;
using rudra::Point2f;

namespace {
std::vector<Point2f> points_of(const float* xy, int n) {
    std::vector<Point2f> p(std::size_t(std::max(n, 0)));
    for (int i = 0; i < n; ++i) p[std::size_t(i)] = {xy[2 * i], xy[2 * i + 1]};
    return p;
}
}  // namespace

extern "C" {

// Corners of `img`, strongest first, written to xy (x, y pairs) up to `cap`; returns how many were found.
int t1_corners(const std::uint8_t* img, int w, int h, int stride, float* xy, int cap) {
    const auto c = rudra::good_corners(Grey8{img, w, h, stride});
    const int n = std::min(int(c.size()), cap);
    for (int i = 0; i < n; ++i) xy[2 * i] = c[std::size_t(i)].x, xy[2 * i + 1] = c[std::size_t(i)].y;
    return int(c.size());
}

// Pyramidal Lucas-Kanade of n points from a to b: out (x, y pairs) and ok (0 where lost).
void t1_track(const std::uint8_t* a, const std::uint8_t* b, int w, int h, int stride, const float* pts, int n, float* out,
              std::uint8_t* ok) {
    const CornerTrackOptions o;
    const rudra::LkPyramid pa(Grey8{a, w, h, stride}, o), pb(Grey8{b, w, h, stride}, o);
    std::vector<Point2f> found;
    std::vector<std::uint8_t> st;
    rudra::track_points(pa, pb, points_of(pts, n), found, st, o);
    for (int i = 0; i < n; ++i)
        out[2 * i] = found[std::size_t(i)].x, out[2 * i + 1] = found[std::size_t(i)].y, ok[i] = st[std::size_t(i)];
}

// RANSAC homography src -> dst (n matches): H9 row-major, mask one byte per match. Returns the inlier count, 0 if none.
int t1_ransac(const float* src, const float* dst, int n, double* H9, std::uint8_t* mask) {
    std::vector<std::uint8_t> m;
    const auto H = rudra::ransac_homography(points_of(src, n), points_of(dst, n), CornerTrackOptions{}, &m);
    if (!H) return 0;
    std::copy(H->h.begin(), H->h.end(), H9);
    std::copy(m.begin(), m.end(), mask);
    return H->inliers;
}

// The whole of H_feat, a -> b. Returns 1 with H9 and the inlier share, 0 if there is no homography.
int t1_corner_homography(const std::uint8_t* a, const std::uint8_t* b, int w, int h, int stride, double* H9,
                         double* inlier_share) {
    const auto H = rudra::corner_homography(Grey8{a, w, h, stride}, Grey8{b, w, h, stride});
    if (!H) return 0;
    std::copy(H->h.begin(), H->h.end(), H9);
    *inlier_share = H->inlier_share;
    return 1;
}

}  // extern "C"
