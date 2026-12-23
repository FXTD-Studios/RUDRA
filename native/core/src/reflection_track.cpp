#include "rudra/core/corner_track.hpp"
#include "rudra/core/reflection.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rudra {

bool track_reflection_window(const Grey8& a, const Grey8& b, ReflectionWindow& win) {
    const int w = a.width, h = a.height;
    if (w < 32 || h < 32 || w != b.width || h != b.height || !a.data || !b.data ||
        a.stride < w || b.stride < w || !reflection_window_error(win).empty()) return false;
    ReflectionWindow hard = win;
    hard.feather = 0;
    const auto region = reflection_window_weights(hard, w, h);
    const auto fit = region_homography(a, b, region);
    if (!fit) return false;
    const auto& m = fit->h;
    const double x = win.cx * w, y = win.cy * h;
    const double z = m[6]*x + m[7]*y + m[8];
    if (!(z > 0.1)) return false;
    const double u = (m[0]*x + m[1]*y + m[2])/z, v = (m[3]*x + m[4]*y + m[5])/z;
    if (std::hypot(u-x, v-y) > 0.25 * std::max(w, h)) return false;
    // Local Jacobian. Keep ellipse/rectangle geometry editable and map free points projectively.
    const double ax = (m[0]-u*m[6])/z, ay = (m[3]-v*m[6])/z;
    const double bx = (m[1]-u*m[7])/z, by = (m[4]-v*m[7])/z;
    const double scale = std::sqrt(ax*by - ay*bx);
    const double angle = std::atan2(ay-bx, ax+by);
    if (!(scale > 0.8 && scale < 1.25 && std::abs(angle) < 0.45) ||
        ax*ax + ay*ay + bx*bx + by*by > 2.15*scale*scale) return false;
    ReflectionWindow out = win;
    out.cx = float(u/w); out.cy = float(v/h);
    out.w *= float(scale); out.h *= float(scale);
    out.angle_deg += float(angle * 180.0 / 3.141592653589793);
    if (out.free) for (std::size_t i = 0; i < win.points.size(); ++i) {
        const auto p = reflection_point_px(win, i, w, h);
        const double d = m[6]*p[0] + m[7]*p[1] + m[8];
        if (!(d > 0.6*z && d < 1.6*z)) return false;
        reflection_set_point_px(out, i, (m[0]*p[0]+m[1]*p[1]+m[2])/d, (m[3]*p[0]+m[4]*p[1]+m[5])/d, w, h);
    }
    if (!reflection_window_error(out).empty()) return false;
    win = std::move(out);
    return true;
}

}  // namespace rudra
