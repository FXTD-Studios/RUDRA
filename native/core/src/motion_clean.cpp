#include "rudra/core/motion_clean.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>

#include "parallel.hpp"

namespace rudra {
namespace {

struct Plane {
    int w = 0, h = 0;
    std::span<const float> p;
    float at(int x, int y) const { return p[std::size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; }
    // Bilinear, clamped at the borders.
    float sample(float x, float y) const {
        x = std::clamp(x, 0.f, float(w - 1)), y = std::clamp(y, 0.f, float(h - 1));
        const int x0 = int(x), y0 = int(y);
        const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
        const float fx = x - float(x0), fy = y - float(y0);
        const float* r0 = &p[std::size_t(y0) * w];
        const float* r1 = &p[std::size_t(y1) * w];
        return (r0[x0] * (1 - fx) + r0[x1] * fx) * (1 - fy) + (r1[x0] * (1 - fx) + r1[x1] * fx) * fy;
    }
};

Plane half(const Plane& a, std::vector<float>& storage) {
    Plane b;
    b.w = std::max(1, a.w / 2), b.h = std::max(1, a.h / 2);
    storage.resize(std::size_t(b.w) * b.h);
    b.p = storage;
    for (int y = 0; y < b.h; ++y)
        for (int x = 0; x < b.w; ++x)
            storage[std::size_t(y) * b.w + x] =
                0.25f * (a.at(2 * x, 2 * y) + a.at(2 * x + 1, 2 * y) + a.at(2 * x, 2 * y + 1) + a.at(2 * x + 1, 2 * y + 1));
    return b;
}

Plane luma_plane(const YuvFrame& f) {
    Plane p;
    p.w = f.width, p.h = f.height, p.p = f.y;
    return p;
}

// Sum of absolute differences of the block at (x0, y0) of `cur`, size bw x bh, against `ref` moved by (dx, dy) whole
// pixels; stops past `limit`.
float sad_int(const Plane& cur, const Plane& ref, int x0, int y0, int bw, int bh, int dx, int dy, float limit) {
    float s = 0;
    const bool inside = x0 + dx >= 0 && y0 + dy >= 0 && x0 + dx + bw <= ref.w && y0 + dy + bh <= ref.h &&
                        x0 >= 0 && y0 >= 0 && x0 + bw <= cur.w && y0 + bh <= cur.h;
    for (int y = 0; y < bh; ++y) {
        if (inside) {
            const float* c = &cur.p[std::size_t(y0 + y) * cur.w + x0];
            const float* r = &ref.p[std::size_t(y0 + y + dy) * ref.w + x0 + dx];
            for (int x = 0; x < bw; ++x) s += std::fabs(c[x] - r[x]);
        } else {
            for (int x = 0; x < bw; ++x) s += std::fabs(cur.at(x0 + x, y0 + y) - ref.at(x0 + x + dx, y0 + y + dy));
        }
        if (s > limit) return s;
    }
    return s;
}

// The same at a half-pixel offset (dx, dy each a multiple of 0.5): the mean of two or four whole-pixel samples.
float sad_half(const Plane& cur, const Plane& ref, int x0, int y0, int bw, int bh, float dx, float dy, float limit) {
    const int ix = int(std::floor(dx)), iy = int(std::floor(dy));
    const bool hx = dx != float(ix), hy = dy != float(iy);
    const bool inside = x0 >= 0 && y0 >= 0 && x0 + bw <= cur.w && y0 + bh <= cur.h && x0 + ix >= 0 && y0 + iy >= 0 &&
                        x0 + ix + bw + 1 <= ref.w && y0 + iy + bh + 1 <= ref.h;
    float s = 0;
    for (int y = 0; y < bh; ++y) {
        if (inside) {
            const float* c = &cur.p[std::size_t(y0 + y) * cur.w + x0];
            const float* r = &ref.p[std::size_t(y0 + y + iy) * ref.w + x0 + ix];
            const float* r2 = hy ? r + ref.w : r;
            if (hx)
                for (int x = 0; x < bw; ++x) s += std::fabs(c[x] - 0.25f * (r[x] + r[x + 1] + r2[x] + r2[x + 1]));
            else
                for (int x = 0; x < bw; ++x) s += std::fabs(c[x] - 0.5f * (r[x] + r2[x]));
        } else {
            for (int x = 0; x < bw; ++x) s += std::fabs(cur.at(x0 + x, y0 + y) - ref.sample(float(x0 + x) + dx, float(y0 + y) + dy));
        }
        if (s > limit) return s;
    }
    return s;
}

// A mean over a (2r+1) x (2r+1) square, edges repeated (two passes of running sums).
void box_mean(std::vector<float>& a, int w, int h, int r, std::vector<float>& t) {
    // Walk rows in both passes. Each column keeps its original running sum order.
    const auto workers = detail::worker_count(a.size(), 131072);
    const float n = float(2 * r + 1);
    detail::parallel_chunks(h, workers, [&](int, std::size_t begin, std::size_t end) {
        for (std::size_t y = begin; y < end; ++y) {
            const float* row = &a[std::size_t(y) * w];
            float s = 0;
            for (int k = -r; k <= r; ++k) s += row[std::clamp(k, 0, w - 1)];
            for (int x = 0; x < w; ++x) {
                t[std::size_t(y) * w + x] = s / n;
                s += row[std::min(x + r + 1, w - 1)] - row[std::max(x - r, 0)];
            }
        }
    });
    detail::parallel_chunks(w, workers, [&](int, std::size_t begin, std::size_t end) {
        std::vector<float> sums(end - begin);
        for (int k = -r; k <= r; ++k) {
            const auto* row = t.data() + std::size_t(std::clamp(k, 0, h - 1)) * w;
            for (auto x = begin; x < end; ++x) sums[x - begin] += row[x];
        }
        for (int y = 0; y < h; ++y) {
            const auto* add = t.data() + std::size_t(std::min(y + r + 1, h - 1)) * w;
            const auto* remove = t.data() + std::size_t(std::max(y - r, 0)) * w;
            auto* dest = a.data() + std::size_t(y) * w;
            for (auto x = begin; x < end; ++x) {
                dest[x] = sums[x - begin] / n;
                sums[x - begin] += add[x] - remove[x];
            }
        }
    });

}

}  // namespace

void MotionField::at(float x, float y, float& vx, float& vy) const {
    const float gx = std::clamp((x - step * 0.5f) / step, 0.f, float(cols - 1));
    const float gy = std::clamp((y - step * 0.5f) / step, 0.f, float(rows - 1));
    const int x0 = int(gx), y0 = int(gy), x1 = std::min(x0 + 1, cols - 1), y1 = std::min(y0 + 1, rows - 1);
    const float fx = gx - x0, fy = gy - y0;
    const std::size_t a = std::size_t(y0) * cols + x0, b = std::size_t(y0) * cols + x1, c = std::size_t(y1) * cols + x0,
                      d = std::size_t(y1) * cols + x1;
    const float w00 = (1 - fx) * (1 - fy), w10 = fx * (1 - fy), w01 = (1 - fx) * fy, w11 = fx * fy;
    vx = dx[a] * w00 + dx[b] * w10 + dx[c] * w01 + dx[d] * w11;
    vy = dy[a] * w00 + dy[b] * w10 + dy[c] * w01 + dy[d] * w11;
}

float MotionField::at_x(float x, float y) const {
    const float gx = std::clamp((x - step * 0.5f) / step, 0.f, float(cols - 1));
    const float gy = std::clamp((y - step * 0.5f) / step, 0.f, float(rows - 1));
    const int x0 = int(gx), y0 = int(gy), x1 = std::min(x0 + 1, cols - 1), y1 = std::min(y0 + 1, rows - 1);
    const float fx = gx - x0, fy = gy - y0;
    auto v = [&](int i, int j) { return dx[std::size_t(j) * cols + i]; };
    return (v(x0, y0) * (1 - fx) + v(x1, y0) * fx) * (1 - fy) + (v(x0, y1) * (1 - fx) + v(x1, y1) * fx) * fy;
}

float MotionField::at_y(float x, float y) const {
    const float gx = std::clamp((x - step * 0.5f) / step, 0.f, float(cols - 1));
    const float gy = std::clamp((y - step * 0.5f) / step, 0.f, float(rows - 1));
    const int x0 = int(gx), y0 = int(gy), x1 = std::min(x0 + 1, cols - 1), y1 = std::min(y0 + 1, rows - 1);
    const float fx = gx - x0, fy = gy - y0;
    auto v = [&](int i, int j) { return dy[std::size_t(j) * cols + i]; };
    return (v(x0, y0) * (1 - fx) + v(x1, y0) * fx) * (1 - fy) + (v(x0, y1) * (1 - fx) + v(x1, y1) * fx) * fy;
}

// Full resolution borrows the frame. The smaller levels belong to this pyramid.
struct MotionPyramid {
    std::vector<float> mid, small;
    Plane base, half_size, quarter;
    explicit MotionPyramid(const YuvFrame& frame)
        : base(luma_plane(frame)), half_size(half(base, mid)), quarter(half(half_size, small)) {}
    MotionPyramid(const MotionPyramid&) = delete;
    MotionPyramid& operator=(const MotionPyramid&) = delete;
};

static MotionField match_pyramids(const MotionPyramid& current, const MotionPyramid& other, const MotionCleanOptions& o) {
    MotionField f;
    const int step = std::max(4, o.step), block = std::max(step, o.block);
    f.step = step;
    f.cols = std::max(1, (current.base.w + step - 1) / step), f.rows = std::max(1, (current.base.h + step - 1) / step);
    f.dx.assign(std::size_t(f.cols) * f.rows, 0.f);
    f.dy.assign(f.dx.size(), 0.f);
    const Plane c0=current.base, c1=current.half_size, c2=current.quarter;
    const Plane r0=other.base, r1=other.half_size, r2=other.quarter;
    const std::size_t n = f.dx.size();
    std::vector<float> cost(n, 0.f);
    const float inf = std::numeric_limits<float>::max();
    // Pass 1, each block on its own: a quarter size over +-search (a block twice as wide there, for context: fine
    // texture aliases at a quarter size), then half size +-2 and full size +-1 around twice the vector.
    detail::parallel_chunks(std::size_t(f.rows), detail::worker_count(n * 4096, 1 << 16), [&](int, std::size_t j0, std::size_t j1) {
        for (std::size_t j = j0; j < j1; ++j)
            for (int i = 0; i < f.cols; ++i) {
                const int cx = i * step + step / 2, cy = int(j) * step + step / 2;   // the block's centre
                const int x0 = cx - block / 2, y0 = cy - block / 2;
                const int b2 = std::max(4, block / 2), x2 = cx / 4 - b2 / 2, y2 = cy / 4 - b2 / 2;
                const float lambda = 0.05f * float(b2 * b2);   // 0.05 code a pixel for each quarter-size pixel moved
                float best = inf;
                int bx = 0, by = 0;
                for (int dy = -o.search; dy <= o.search; ++dy)
                    for (int dx = -o.search; dx <= o.search; ++dx) {
                        const float pen = lambda * float(std::abs(dx) + std::abs(dy));
                        const float c = sad_int(c2, r2, x2, y2, b2, b2, dx, dy, best - pen) + pen;
                        if (c < best) best = c, bx = dx, by = dy;
                    }
                int vx = bx * 2, vy = by * 2;
                for (int level = 1; level >= 0; --level) {
                    const Plane& cc = level ? c1 : c0;
                    const Plane& rr = level ? r1 : r0;
                    const int s = level ? 2 : 1, bb = block / s, xx = x0 / s, yy = y0 / s, r = level ? 2 : 1;
                    best = inf;
                    int ux = vx, uy = vy;
                    for (int dy = -r; dy <= r; ++dy)
                        for (int dx = -r; dx <= r; ++dx) {
                            const float c = sad_int(cc, rr, xx, yy, bb, bb, vx + dx, vy + dy, best);
                            if (c < best) best = c, ux = vx + dx, uy = vy + dy;
                        }
                    vx = level ? ux * 2 : ux, vy = level ? uy * 2 : uy;
                }
                const std::size_t k = j * std::size_t(f.cols) + std::size_t(i);
                f.dx[k] = float(vx), f.dy[k] = float(vy), cost[k] = best;
            }
    });
    // Pass 2: each block tries its neighbours' vectors too (a block lost in a repeating texture takes the motion around
    // it), then half a pixel around the best.
    const std::vector<float> dx1 = f.dx, dy1 = f.dy;
    detail::parallel_chunks(std::size_t(f.rows), detail::worker_count(n * 4096, 1 << 16), [&](int, std::size_t j0, std::size_t j1) {
        for (std::size_t j = j0; j < j1; ++j)
            for (int i = 0; i < f.cols; ++i) {
                const int cx = i * step + step / 2, cy = int(j) * step + step / 2;
                const int x0 = cx - block / 2, y0 = cy - block / 2;
                const std::size_t k = j * std::size_t(f.cols) + std::size_t(i);
                float best = cost[k];
                int vx = int(dx1[k]), vy = int(dy1[k]);
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di) {
                        const int ii = i + di, jj = int(j) + dj;
                        if ((!di && !dj) || ii < 0 || jj < 0 || ii >= f.cols || jj >= f.rows) continue;
                        const std::size_t kk = std::size_t(jj) * f.cols + std::size_t(ii);
                        const int tx = int(dx1[kk]), ty = int(dy1[kk]);
                        if (tx == vx && ty == vy) continue;
                        const float c = sad_int(c0, r0, x0, y0, block, block, tx, ty, best);
                        if (c < best) best = c, vx = tx, vy = ty;
                    }
                float fx = float(vx), fy = float(vy);
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (!dx && !dy) continue;
                        const float tx = float(vx) + 0.5f * dx, ty = float(vy) + 0.5f * dy;
                        const float c = sad_half(c0, r0, x0, y0, block, block, tx, ty, best);
                        if (c < best) best = c, fx = tx, fy = ty;
                    }
                f.dx[k] = fx, f.dy[k] = fy;
            }
    });
    return f;
}

MotionField estimate_motion(const YuvFrame& cur, const YuvFrame& ref, const MotionCleanOptions& o) {
    if (cur.width != ref.width || cur.height != ref.height || cur.width < 16 || cur.height < 16) {
        MotionField f;
        f.step = std::max(4, o.step);
        f.cols = std::max(1, (cur.width + f.step - 1) / f.step);
        f.rows = std::max(1, (cur.height + f.step - 1) / f.step);
        f.dx.assign(std::size_t(f.cols) * f.rows, 0.f);
        f.dy.assign(f.dx.size(), 0.f);
        return f;
    }
    return match_pyramids(MotionPyramid(cur), MotionPyramid(ref), o);
}

YuvFrame motion_clean_frame(const YuvFrame& cur, const std::vector<const YuvFrame*>& neighbours, const MotionCleanOptions& o) {
    YuvFrame out = cur;
    const int w = cur.width, h = cur.height, cw = cur.cw, ch = cur.ch;
    if (w < 16 || h < 16 || o.strength <= 0.f) return out;
    const int sx = cw > 0 ? std::max(1, w / cw) : 1, sy = ch > 0 ? std::max(1, h / ch) : 1;   // 2,2 for 4:2:0
    std::vector<float> ay(cur.y.size()), wy(cur.y.size(), o.self_weight);
    std::vector<float> au(cur.u.size()), av(cur.v.size()), wc(cur.u.size(), o.self_weight);
    for (std::size_t i = 0; i < ay.size(); ++i) ay[i] = cur.y[i] * o.self_weight;
    for (std::size_t i = 0; i < au.size(); ++i) au[i] = cur.u[i] * o.self_weight, av[i] = cur.v[i] * o.self_weight;
    const MotionPyramid current(cur);
    std::vector<float> scratch(std::max(cur.y.size(), cur.u.size()));
    std::vector<float> warped(cur.y.size()), diff(cur.y.size());
    std::vector<float> wu(cur.u.size()), wv(cur.v.size()), cd(cur.u.size()), cwt(cur.u.size());
    const float inv_s2 = 1.f / (o.sigma * o.sigma), inv_cs2 = 1.f / (o.chroma_sigma * o.chroma_sigma);
    for (const YuvFrame* nb : neighbours) {
        if (!nb || nb->width != w || nb->height != h || nb->cw != cw || nb->ch != ch) continue;
        const MotionField mf = match_pyramids(current, MotionPyramid(*nb), o);
        const Plane ny = luma_plane(*nb);
        Plane nu, nv;
        nu.w = nv.w = cw, nu.h = nv.h = ch, nu.p = nb->u, nv.p = nb->v;
        // The neighbour moved onto this frame, and how far it is from it.
        detail::parallel_chunks(std::size_t(h), detail::worker_count(cur.y.size()), [&](int, std::size_t y0, std::size_t y1) {
            for (std::size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = y * std::size_t(w) + std::size_t(x);
                    float vx, vy;
                    mf.at(float(x), float(y), vx, vy);
                    warped[i] = ny.sample(float(x) + vx, float(y) + vy);
                    diff[i] = std::fabs(warped[i] - cur.y[i]);
                }
        });
        box_mean(diff, w, h, 2, scratch);
        detail::parallel_chunks(std::size_t(h), detail::worker_count(cur.y.size()), [&](int, std::size_t y0, std::size_t y1) {
            for (std::size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = y * std::size_t(w) + std::size_t(x);
                    const float k = std::exp(-diff[i] * diff[i] * inv_s2);
                    diff[i] = k;   // now the weight
                    ay[i] += k * warped[i];
                    wy[i] += k;
                }
        });
        if (cw <= 0 || ch <= 0) continue;
        detail::parallel_chunks(std::size_t(ch), detail::worker_count(cur.u.size()), [&](int, std::size_t y0, std::size_t y1) {
            for (std::size_t y = y0; y < y1; ++y)
                for (int x = 0; x < cw; ++x) {
                    const std::size_t i = y * std::size_t(cw) + std::size_t(x);
                    const float lx = float(x * sx) + 0.5f * float(sx - 1), ly = float(y * sy) + 0.5f * float(sy - 1);
                    float vx, vy;
                    mf.at(lx, ly, vx, vy);
                    vx /= float(sx), vy /= float(sy);
                    wu[i] = nu.sample(float(x) + vx, float(y) + vy);
                    wv[i] = nv.sample(float(x) + vx, float(y) + vy);
                    cd[i] = std::fabs(wu[i] - cur.u[i]) + std::fabs(wv[i] - cur.v[i]);
                    float lw = 0;   // luma's weight over the chroma sample's pixels
                    for (int yy = 0; yy < sy; ++yy)
                        for (int xx = 0; xx < sx; ++xx)
                            lw += diff[std::size_t(std::min(int(y) * sy + yy, h - 1)) * w + std::size_t(std::min(x * sx + xx, w - 1))];
                    cwt[i] = lw / float(sx * sy);
                }
        });
        box_mean(cd, cw, ch, 1, scratch);
        for (std::size_t i = 0; i < cd.size(); ++i) {
            const float k = cwt[i] * std::exp(-cd[i] * cd[i] * inv_cs2);
            au[i] += k * wu[i], av[i] += k * wv[i], wc[i] += k;
        }
    }
    const float s = std::clamp(o.strength, 0.f, 1.f);
    for (std::size_t i = 0; i < out.y.size(); ++i) out.y[i] = cur.y[i] + s * (ay[i] / wy[i] - cur.y[i]);
    for (std::size_t i = 0; i < out.u.size(); ++i) {
        out.u[i] = cur.u[i] + s * (au[i] / wc[i] - cur.u[i]);
        out.v[i] = cur.v[i] + s * (av[i] / wc[i] - cur.v[i]);
    }
    return out;
}

bool motion_clean_cut(const YuvFrame& a, const YuvFrame& b) {
    // The two frames' 8 x 8 block means: within a shot they go together (a correlation near 1, even through a pan or a
    // fade), across a cut they do not.
    if (a.width != b.width || a.height != b.height || a.width < 16 || a.height < 16) return true;
    const int bw = a.width / 8, bh = a.height / 8;
    double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            double ma = 0, mb = 0;
            for (int y = by * 8; y < by * 8 + 8; ++y)
                for (int x = bx * 8; x < bx * 8 + 8; ++x) {
                    const std::size_t i = std::size_t(y) * a.width + x;
                    ma += a.y[i], mb += b.y[i];
                }
            ma /= 64, mb /= 64;
            sa += ma, sb += mb, saa += ma * ma, sbb += mb * mb, sab += ma * mb;
        }
    const double n = double(bw) * bh;
    const double va = saa / n - (sa / n) * (sa / n), vb = sbb / n - (sb / n) * (sb / n), cov = sab / n - (sa / n) * (sb / n);
    if (va < 1.0 || vb < 1.0) return std::fabs(sa - sb) / n > 30.0;   // flat frames (a fade to black): their levels
    return cov / std::sqrt(va * vb) < 0.4;
}

void MotionClean::push(YuvFrame f) {
    if (!window_.empty() && motion_clean_cut(window_.back(), f)) cut_at_.push_back(window_.size());   // a cut
    window_.push_back(std::move(f));
}

bool MotionClean::ready() const {
    if (next_ >= window_.size()) return false;
    if (done_ || next_ + std::size_t(std::max(0, o_.radius)) < window_.size()) return true;
    // A cut after it: every neighbour it can use is here.
    for (std::size_t c : cut_at_)
        if (c > next_) return true;
    return false;
}

YuvFrame MotionClean::pop() {
    const std::size_t i = next_;
    // The neighbours inside this frame's stretch between cuts.
    std::size_t lo = 0, hi = window_.size();
    for (std::size_t c : cut_at_) {
        if (c <= i) lo = std::max(lo, c);
        else hi = std::min(hi, c);
    }
    std::vector<const YuvFrame*> nb;
    for (int d = 1; d <= o_.radius; ++d) {
        if (i >= std::size_t(d) && i - std::size_t(d) >= lo) nb.push_back(&window_[i - std::size_t(d)]);
        if (i + std::size_t(d) < hi) nb.push_back(&window_[i + std::size_t(d)]);
    }
    YuvFrame out = motion_clean_frame(window_[i], nb, o_);
    ++next_;
    // Drop what no later frame needs.
    while (next_ > std::size_t(std::max(0, o_.radius))) {
        window_.pop_front();
        --next_;
        for (auto& c : cut_at_) c = c > 0 ? c - 1 : 0;
        cut_at_.erase(std::remove(cut_at_.begin(), cut_at_.end(), std::size_t(0)), cut_at_.end());
    }
    return out;
}

void MotionClean::finish() { done_ = true; }

void MotionClean::reset() {
    if (!window_.empty()) cut_at_.push_back(window_.size());
}

}  // namespace rudra
