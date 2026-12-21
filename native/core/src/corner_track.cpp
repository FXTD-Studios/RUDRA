#include "rudra/core/corner_track.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <stdexcept>
#include <utility>

#include "parallel.hpp"

namespace rudra {
namespace {

int reflect101(int i, int n) {
    if (n <= 1) return 0;
    while (i < 0 || i >= n) i = i < 0 ? -i : 2 * n - 2 - i;
    return i;
}

// ------------------------------------------------------------------------------------------------ small linear algebra

// A symmetric n x n matrix (row-major, n <= 9) by cyclic Jacobi rotations, as OpenCV's eigen() does for symmetric
// input. Values descending; vectors[k * n + i] is component i of the k-th vector.
void sym_eigen(const double* a_in, int n, double* values, double* vectors) {
    double a[81], v[81] = {};
    std::copy(a_in, a_in + n * n, a);
    for (int i = 0; i < n; ++i) v[i * n + i] = 1;
    for (int sweep = 0; sweep < 64; ++sweep) {
        double off = 0, diag = 0;
        for (int i = 0; i < n; ++i) {
            diag += a[i * n + i] * a[i * n + i];
            for (int j = i + 1; j < n; ++j) off += a[i * n + j] * a[i * n + j];
        }
        if (off == 0 || off <= 1e-32 * diag) break;
        for (int p = 0; p < n - 1; ++p)
            for (int q = p + 1; q < n; ++q) {
                const double apq = a[p * n + q];
                if (apq == 0) continue;
                const double theta = (a[q * n + q] - a[p * n + p]) / (2 * apq);
                const double t = (theta >= 0 ? 1.0 : -1.0) / (std::abs(theta) + std::sqrt(theta * theta + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < n; ++k) {
                    const double akp = a[k * n + p], akq = a[k * n + q];
                    a[k * n + p] = c * akp - s * akq, a[k * n + q] = s * akp + c * akq;
                }
                for (int k = 0; k < n; ++k) {
                    const double apk = a[p * n + k], aqk = a[q * n + k];
                    a[p * n + k] = c * apk - s * aqk, a[q * n + k] = s * apk + c * aqk;
                }
                for (int k = 0; k < n; ++k) {
                    const double vkp = v[k * n + p], vkq = v[k * n + q];
                    v[k * n + p] = c * vkp - s * vkq, v[k * n + q] = s * vkp + c * vkq;
                }
            }
    }
    int order[9];
    for (int k = 0; k < n; ++k) {   // insertion sort, largest first
        int j = k;
        for (; j > 0 && a[order[j - 1] * n + order[j - 1]] < a[k * n + k]; --j) order[j] = order[j - 1];
        order[j] = k;
    }
    for (int k = 0; k < n; ++k) {
        values[k] = a[order[k] * n + order[k]];
        for (int i = 0; i < n; ++i) vectors[k * n + i] = v[i * n + order[k]];
    }
}

// x = A^-1 b for symmetric A through its eigenvectors, dropping eigenvalues at rounding level (OpenCV's DECOMP_EIG).
void solve_sym(const double* A, const double* b, int n, double* x) {
    double w[9], u[81];
    sym_eigen(A, n, w, u);
    double thr = 0;
    for (int k = 0; k < n; ++k) thr += std::abs(w[k]);
    thr *= 2 * DBL_EPSILON;
    std::fill(x, x + n, 0.0);
    for (int k = 0; k < n; ++k) {
        if (std::abs(w[k]) <= thr) continue;
        double ub = 0;
        for (int i = 0; i < n; ++i) ub += u[k * n + i] * b[i];
        ub /= w[k];
        for (int i = 0; i < n; ++i) x[i] += ub * u[k * n + i];
    }
}

// The largest |diagonal entry| of A^-1 (symmetric A), as OpenCV's LM solver takes it from invert(A, DECOMP_EIG).
double max_inverse_diagonal(const double* A, int n) {
    double w[9], u[81];
    sym_eigen(A, n, w, u);
    double thr = 0;
    for (int k = 0; k < n; ++k) thr += std::abs(w[k]);
    thr *= 2 * DBL_EPSILON;
    double best = DBL_EPSILON;
    for (int i = 0; i < n; ++i) {
        double d = 0;
        for (int k = 0; k < n; ++k)
            if (std::abs(w[k]) > thr) d += u[k * n + i] * u[k * n + i] / w[k];
        best = std::max(best, std::abs(d));
    }
    return best;
}

// ------------------------------------------------------------------------------------------------ pyramid

struct U8Plane {
    int w = 0, h = 0;
    std::vector<std::uint8_t> p;
    int at(int x, int y) const { return p[std::size_t(y) * w + x]; }
};

U8Plane copy_of(const Grey8& g) {
    U8Plane u;
    u.w = g.width, u.h = g.height;
    u.p.resize(std::size_t(u.w) * u.h);
    for (int y = 0; y < u.h; ++y) std::copy(g.data + y * g.stride, g.data + y * g.stride + u.w, &u.p[std::size_t(y) * u.w]);
    return u;
}

// OpenCV pyrDown on 8-bit: the [1 4 6 4 1] filter both ways, every other pixel, reflect-101 borders, rounded.
U8Plane pyr_down(const U8Plane& s) {
    static constexpr int k[5] = {1, 4, 6, 4, 1};
    U8Plane d;
    d.w = (s.w + 1) / 2, d.h = (s.h + 1) / 2;
    d.p.resize(std::size_t(d.w) * d.h);
    std::vector<int> xi(std::size_t(d.w) * 5);
    for (int x = 0; x < d.w; ++x)
        for (int i = 0; i < 5; ++i) xi[std::size_t(x) * 5 + i] = reflect101(2 * x - 2 + i, s.w);
    std::vector<int> acc(std::size_t(d.w));
    for (int y = 0; y < d.h; ++y) {
        std::fill(acc.begin(), acc.end(), 0);
        for (int j = 0; j < 5; ++j) {
            const int sy = reflect101(2 * y - 2 + j, s.h);
            const std::uint8_t* row = &s.p[std::size_t(sy) * s.w];
            for (int x = 0; x < d.w; ++x) {
                const int* t = &xi[std::size_t(x) * 5];
                acc[std::size_t(x)] += k[j] * (row[t[0]] + 4 * row[t[1]] + 6 * row[t[2]] + 4 * row[t[3]] + row[t[4]]);
            }
        }
        for (int x = 0; x < d.w; ++x) d.p[std::size_t(y) * d.w + x] = std::uint8_t((acc[std::size_t(x)] + 128) >> 8);
    }
    return d;
}

LkPyramid::Level make_level(const U8Plane& u, int pad) {
    LkPyramid::Level L;
    L.w = u.w, L.h = u.h, L.pad = pad, L.pw = u.w + 2 * pad;
    const std::size_t total = std::size_t(L.pw) * (u.h + 2 * pad);
    L.img.assign(total, 0.f), L.dx.assign(total, 0.f), L.dy.assign(total, 0.f);
    for (int y = -pad; y < u.h + pad; ++y)
        for (int x = -pad; x < u.w + pad; ++x)
            L.img[std::size_t(y + pad) * L.pw + (x + pad)] = float(u.at(reflect101(x, u.w), reflect101(y, u.h)));
    // OpenCV calcSharrDeriv: (3 10 3) smoothing across, a central difference along; reflect-101 inside the frame.
    // Its values are 32 x the gradient in codes per pixel; stored here divided by 32.
    std::vector<int> t0(std::size_t(u.w) + 2), t1(std::size_t(u.w) + 2);
    for (int y = 0; y < u.h; ++y) {
        const int y0 = reflect101(y - 1, u.h), y2 = reflect101(y + 1, u.h);
        for (int x = 0; x < u.w; ++x) {
            const int a = u.at(x, y0), b = u.at(x, y), c = u.at(x, y2);
            t0[std::size_t(x) + 1] = (a + c) * 3 + b * 10;
            t1[std::size_t(x) + 1] = c - a;
        }
        t0[0] = t0[std::size_t(reflect101(-1, u.w)) + 1], t1[0] = t1[std::size_t(reflect101(-1, u.w)) + 1];
        t0[std::size_t(u.w) + 1] = t0[std::size_t(reflect101(u.w, u.w)) + 1];
        t1[std::size_t(u.w) + 1] = t1[std::size_t(reflect101(u.w, u.w)) + 1];
        for (int x = 0; x < u.w; ++x) {
            const std::size_t i = std::size_t(x) + 1;
            const std::size_t o = std::size_t(y + pad) * L.pw + (x + pad);
            L.dx[o] = float(t0[i + 1] - t0[i - 1]) * (1.f / 32.f);
            L.dy[o] = float((t1[i + 1] + t1[i - 1]) * 3 + t1[i] * 10) * (1.f / 32.f);
        }
    }
    return L;
}

// ------------------------------------------------------------------------------------------------ RANSAC

// OpenCV's cv::RNG (multiply-with-carry), so RANSAC draws the same sets OpenCV would.
struct CvRng {
    std::uint64_t state;
    explicit CvRng(std::uint64_t s) : state(s ? s : 0xffffffffu) {}
    unsigned next() {
        state = std::uint64_t(unsigned(state)) * 4164903690u + unsigned(state >> 32);
        return unsigned(state);
    }
    int uniform(int a, int b) { return a == b ? a : int(next() % unsigned(b - a) + unsigned(a)); }
};

using H9 = std::array<double, 9>;

// OpenCV HomographyEstimatorCallback::runKernel: normalised DLT, the eigenvector of the smallest eigenvalue.
bool dlt(const Point2f* M, const Point2f* m, int count, H9& H) {
    double cMx = 0, cMy = 0, cmx = 0, cmy = 0, sMx = 0, sMy = 0, smx = 0, smy = 0;
    for (int i = 0; i < count; ++i) cmx += m[i].x, cmy += m[i].y, cMx += M[i].x, cMy += M[i].y;
    cmx /= count, cmy /= count, cMx /= count, cMy /= count;
    for (int i = 0; i < count; ++i) {
        smx += std::abs(m[i].x - cmx), smy += std::abs(m[i].y - cmy);
        sMx += std::abs(M[i].x - cMx), sMy += std::abs(M[i].y - cMy);
    }
    if (std::abs(smx) < DBL_EPSILON || std::abs(smy) < DBL_EPSILON || std::abs(sMx) < DBL_EPSILON ||
        std::abs(sMy) < DBL_EPSILON)
        return false;
    smx = count / smx, smy = count / smy, sMx = count / sMx, sMy = count / sMy;
    double LtL[81] = {};
    for (int i = 0; i < count; ++i) {
        const double x = (m[i].x - cmx) * smx, y = (m[i].y - cmy) * smy;
        const double X = (M[i].x - cMx) * sMx, Y = (M[i].y - cMy) * sMy;
        const double Lx[9] = {X, Y, 1, 0, 0, 0, -x * X, -x * Y, -x};
        const double Ly[9] = {0, 0, 0, X, Y, 1, -y * X, -y * Y, -y};
        for (int j = 0; j < 9; ++j)
            for (int k = j; k < 9; ++k) LtL[j * 9 + k] += Lx[j] * Lx[k] + Ly[j] * Ly[k];
    }
    for (int j = 0; j < 9; ++j)
        for (int k = 0; k < j; ++k) LtL[j * 9 + k] = LtL[k * 9 + j];
    double w[9], v[81];
    sym_eigen(LtL, 9, w, v);
    const double* H0 = &v[8 * 9];
    const double inv[9] = {1 / smx, 0, cmx, 0, 1 / smy, cmy, 0, 0, 1};
    const double norm2[9] = {sMx, 0, -cMx * sMx, 0, sMy, -cMy * sMy, 0, 0, 1};
    double T[9], R[9];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            T[r * 3 + c] = 0;
            for (int k = 0; k < 3; ++k) T[r * 3 + c] += inv[r * 3 + k] * H0[k * 3 + c];
        }
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            R[r * 3 + c] = 0;
            for (int k = 0; k < 3; ++k) R[r * 3 + c] += T[r * 3 + k] * norm2[k * 3 + c];
        }
    if (R[8] == 0 || !std::isfinite(R[8])) return false;
    for (int i = 0; i < 9; ++i) H[std::size_t(i)] = R[i] / R[8];
    return true;
}

// OpenCV computeError: the squared forward reprojection error (the model has h[8] = 1).
int find_inliers(const std::vector<Point2f>& M, const std::vector<Point2f>& m, const H9& H, float thr2,
                 std::vector<std::uint8_t>& mask) {
    int good = 0;
    mask.resize(M.size());
    for (std::size_t i = 0; i < M.size(); ++i) {
        const double ww = 1. / (H[6] * M[i].x + H[7] * M[i].y + 1.);
        const double dx = (H[0] * M[i].x + H[1] * M[i].y + H[2]) * ww - m[i].x;
        const double dy = (H[3] * M[i].x + H[4] * M[i].y + H[5]) * ww - m[i].y;
        const float e = float(dx * dx + dy * dy);
        mask[i] = e <= thr2;
        good += mask[i];
    }
    return good;
}

// OpenCV haveCollinearPoints: whether the last of `count` points lies on a line through two earlier ones.
bool collinear_last(const Point2f* p, int count) {
    const int i = count - 1;
    for (int j = 0; j < i; ++j) {
        const double dx1 = p[j].x - p[i].x, dy1 = p[j].y - p[i].y;
        for (int k = 0; k < j; ++k) {
            const double dx2 = p[k].x - p[i].x, dy2 = p[k].y - p[i].y;
            if (std::abs(dx2 * dy1 - dy2 * dx1) <= FLT_EPSILON * (std::abs(dx1) + std::abs(dy1) + std::abs(dx2) + std::abs(dy2)))
                return true;
        }
    }
    return false;
}

double det3(const Point2f& a, const Point2f& b, const Point2f& c) {
    return double(a.x) * (double(b.y) - c.y) - double(a.y) * (double(b.x) - c.x) + (double(b.x) * c.y - double(b.y) * c.x);
}

// OpenCV HomographyEstimatorCallback::checkSubset: no three collinear, and every triangle keeps its orientation.
bool check_subset(const Point2f* src, const Point2f* dst) {
    if (collinear_last(src, 4) || collinear_last(dst, 4)) return false;
    static constexpr int tt[4][3] = {{0, 1, 2}, {1, 2, 3}, {0, 2, 3}, {0, 1, 3}};
    int negative = 0;
    for (const auto& t : tt) negative += det3(src[t[0]], src[t[1]], src[t[2]]) * det3(dst[t[0]], dst[t[1]], dst[t[2]]) < 0;
    return negative == 0 || negative == 4;
}

int update_iterations(double p, double ep, int model_points, int max_iters) {
    p = std::clamp(p, 0., 1.), ep = std::clamp(ep, 0., 1.);
    double num = std::max(1. - p, DBL_MIN);
    double denom = 1. - std::pow(1. - ep, model_points);
    if (denom < DBL_MIN) return 0;
    num = std::log(num), denom = std::log(denom);
    return denom >= 0 || -num >= max_iters * (-denom) ? max_iters : int(std::lround(num / denom));
}

// OpenCV HomographyRefineCallback: residuals of the forward error and their Jacobian in h[0..7].
void refine_residuals(const std::vector<Point2f>& M, const std::vector<Point2f>& m, const double* h,
                      std::vector<double>& r, std::vector<double>* J) {
    const std::size_t n = M.size();
    r.resize(2 * n);
    if (J) J->resize(16 * n);
    for (std::size_t i = 0; i < n; ++i) {
        const double Mx = M[i].x, My = M[i].y;
        double ww = h[6] * Mx + h[7] * My + 1.;
        ww = std::abs(ww) > DBL_EPSILON ? 1. / ww : 0;
        const double xi = (h[0] * Mx + h[1] * My + h[2]) * ww;
        const double yi = (h[3] * Mx + h[4] * My + h[5]) * ww;
        r[2 * i] = xi - m[i].x, r[2 * i + 1] = yi - m[i].y;
        if (J) {
            double* j = &(*J)[16 * i];
            j[0] = Mx * ww, j[1] = My * ww, j[2] = ww, j[3] = j[4] = j[5] = 0, j[6] = -Mx * ww * xi, j[7] = -My * ww * xi;
            j[8] = j[9] = j[10] = 0, j[11] = Mx * ww, j[12] = My * ww, j[13] = ww, j[14] = -Mx * ww * yi, j[15] = -My * ww * yi;
        }
    }
}

// OpenCV's Levenberg-Marquardt (LMSolverImpl, Fletcher's update of lambda) on h[0..7].
void refine_lm(const std::vector<Point2f>& M, const std::vector<Point2f>& m, H9& H, int max_iters) {
    constexpr int lx = 8;
    double x[lx], xd[lx], A[lx * lx], Ap[lx * lx], v[lx], d[lx], D[lx];
    std::copy(H.begin(), H.begin() + lx, x);
    std::vector<double> r, J;
    auto normal = [&](const std::vector<double>& jac, const std::vector<double>& res) {
        std::fill(A, A + lx * lx, 0.0), std::fill(v, v + lx, 0.0);
        for (std::size_t row = 0; row < res.size(); ++row) {
            const double* jr = &jac[row * lx];
            for (int a = 0; a < lx; ++a) {
                v[a] += jr[a] * res[row];
                for (int b = 0; b < lx; ++b) A[a * lx + b] += jr[a] * jr[b];
            }
        }
    };
    auto sq = [](const std::vector<double>& res) { double s = 0; for (double e : res) s += e * e; return s; };
    refine_residuals(M, m, x, r, &J);
    double S = sq(r);
    normal(J, r);
    for (int i = 0; i < lx; ++i) D[i] = A[i * lx + i];
    const double Rlo = 0.25, Rhi = 0.75;
    double lambda = 1, lc = 0.75;
    for (int iter = 0;;) {
        std::copy(A, A + lx * lx, Ap);
        for (int i = 0; i < lx; ++i) Ap[i * lx + i] += lambda * D[i];
        solve_sym(Ap, v, lx, d);
        for (int i = 0; i < lx; ++i) xd[i] = x[i] - d[i];
        refine_residuals(M, m, xd, r, nullptr);
        const double Sd = sq(r);
        double dS = 0;   // d . (2 v - A d)
        for (int i = 0; i < lx; ++i) {
            double Ad = 0;
            for (int j = 0; j < lx; ++j) Ad += A[i * lx + j] * d[j];
            dS += d[i] * (2 * v[i] - Ad);
        }
        const double R = (S - Sd) / (std::abs(dS) > DBL_EPSILON ? dS : 1);
        if (R > Rhi) {
            lambda *= 0.5;
            if (lambda < lc) lambda = 0;
        } else if (R < Rlo) {
            double t = 0;
            for (int i = 0; i < lx; ++i) t += d[i] * v[i];
            double nu = (Sd - S) / (std::abs(t) > DBL_EPSILON ? t : 1) + 2;
            nu = std::min(std::max(nu, 2.), 10.);
            if (lambda == 0) {
                lambda = lc = 1. / max_inverse_diagonal(A, lx);
                nu *= 0.5;
            }
            lambda *= nu;
        }
        if (Sd < S) {
            S = Sd;
            std::copy(xd, xd + lx, x);
            refine_residuals(M, m, x, r, &J);
            normal(J, r);
        }
        ++iter;
        double dmax = 0, rmax = 0;
        for (int i = 0; i < lx; ++i) dmax = std::max(dmax, std::abs(d[i]));
        for (double e : r) rmax = std::max(rmax, std::abs(e));
        if (!(iter < max_iters && dmax >= FLT_EPSILON && rmax >= FLT_EPSILON)) break;
    }
    std::copy(x, x + lx, H.begin());
}

}  // namespace

// ------------------------------------------------------------------------------------------------ corners

std::vector<Point2f> good_corners(const Grey8& img, const CornerTrackOptions& o) {
    const int w = img.width, h = img.height;
    if (w < 3 || h < 3 || !img.data) return {};
    auto px = [&](int x, int y) -> int { return img.data[std::ptrdiff_t(reflect101(y, h)) * img.stride + reflect101(x, w)]; };
    // OpenCV cornerMinEigenVal(blockSize 3, Sobel 3): Sobel scaled by 1 / (4 * 3 * 255), products summed over 3 x 3
    // (reflect-101, double sums), then the smaller eigenvalue of [a b; b c] with a, c halved.
    const float scale = float(1.0 / (4.0 * 3.0 * 255.0));
    const std::size_t n = std::size_t(w) * h;
    std::vector<float> cxx(n), cxy(n), cyy(n), eig(n);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int gx = (px(x + 1, y - 1) - px(x - 1, y - 1)) + 2 * (px(x + 1, y) - px(x - 1, y)) + (px(x + 1, y + 1) - px(x - 1, y + 1));
            const int gy = (px(x - 1, y + 1) - px(x - 1, y - 1)) + 2 * (px(x, y + 1) - px(x, y - 1)) + (px(x + 1, y + 1) - px(x + 1, y - 1));
            const float fx = float(gx) * scale, fy = float(gy) * scale;
            const std::size_t i = std::size_t(y) * w + x;
            cxx[i] = fx * fx, cxy[i] = fx * fy, cyy[i] = fy * fy;
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double sxx = 0, sxy = 0, syy = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                const std::size_t row = std::size_t(reflect101(y + dy, h)) * w;
                for (int dx = -1; dx <= 1; ++dx) {
                    const std::size_t i = row + std::size_t(reflect101(x + dx, w));
                    sxx += cxx[i], sxy += cxy[i], syy += cyy[i];
                }
            }
            const float a = float(sxx) * 0.5f, b = float(sxy), c = float(syy) * 0.5f;
            eig[std::size_t(y) * w + x] = (a + c) - std::sqrt((a - c) * (a - c) + b * b);
        }
    const float maxv = *std::max_element(eig.begin(), eig.end());
    const float thr = float(double(maxv) * o.quality);
    for (float& e : eig) e = e > thr ? e : 0.f;
    // 3 x 3 local maxima away from the 1-pixel border, strongest first; ties: the later pixel first (OpenCV sorts
    // pointers into the response, breaking ties by address).
    std::vector<std::uint32_t> cand;
    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x) {
            const float val = eig[std::size_t(y) * w + x];
            if (val == 0) continue;
            float m = val;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) m = std::max(m, eig[std::size_t(y + dy) * w + (x + dx)]);
            if (val == m) cand.push_back(std::uint32_t(std::size_t(y) * w + x));
        }
    std::sort(cand.begin(), cand.end(), [&](std::uint32_t a, std::uint32_t b) {
        return eig[a] > eig[b] ? true : eig[a] < eig[b] ? false : a > b;
    });
    std::vector<Point2f> out;
    const int cell = int(std::lround(o.min_distance));
    if (o.min_distance >= 1 && cell >= 1) {
        const int gw = (w + cell - 1) / cell, gh = (h + cell - 1) / cell;
        std::vector<std::vector<Point2f>> grid(std::size_t(gw) * gh);
        const float md2 = float(o.min_distance * o.min_distance);
        for (std::uint32_t idx : cand) {
            const int y = int(idx / unsigned(w)), x = int(idx % unsigned(w));
            const int xc = x / cell, yc = y / cell;
            bool good = true;
            for (int yy = std::max(0, yc - 1); good && yy <= std::min(gh - 1, yc + 1); ++yy)
                for (int xx = std::max(0, xc - 1); good && xx <= std::min(gw - 1, xc + 1); ++xx)
                    for (const Point2f& q : grid[std::size_t(yy) * gw + xx]) {
                        const float dx = float(x) - q.x, dy = float(y) - q.y;
                        if (dx * dx + dy * dy < md2) { good = false; break; }
                    }
            if (!good) continue;
            grid[std::size_t(yc) * gw + xc].push_back({float(x), float(y)});
            out.push_back({float(x), float(y)});
            if (o.max_corners > 0 && int(out.size()) == o.max_corners) break;
        }
    } else {
        for (std::uint32_t idx : cand) {
            out.push_back({float(idx % unsigned(w)), float(idx / unsigned(w))});
            if (o.max_corners > 0 && int(out.size()) == o.max_corners) break;
        }
    }
    return out;
}

// ------------------------------------------------------------------------------------------------ tracking

LkPyramid::LkPyramid(const Grey8& img, const CornerTrackOptions& o) {
    if (!img.data || img.width < 1 || img.height < 1) return;
    const int pad = o.window + 2;
    U8Plane cur = copy_of(img);
    // OpenCV buildOpticalFlowPyramid: a level is added only while the next one would be larger than the window.
    for (int level = 0; level <= o.max_level; ++level) {
        if (level) cur = pyr_down(cur);
        levels_.push_back(make_level(cur, pad));
        const int nw = (cur.w + 1) / 2, nh = (cur.h + 1) / 2;
        if (nw <= o.window || nh <= o.window) break;
    }
}

namespace {

// One point through the pyramid, coarse to fine (OpenCV's LKTrackerInvoker). Iw, Ixw, Iyw: window-sized scratch.
void track_one(const LkPyramid& from, const LkPyramid& to, int top, const Point2f& point, const Point2f* guess,
               Point2f& found, std::uint8_t& ok, const CornerTrackOptions& o, float* Iw, float* Ixw, float* Iyw) {
    const int win = o.window, area = win * win;
    const float half = float(win - 1) * 0.5f;
    const double eps2 = o.epsilon * o.epsilon;
    // OpenCV's sums use gradients 32 x these, scaled by 2^-20: 1/1024 of the sums here. Its eigenvalue test and
    // determinant test are kept in that scaling (the step itself does not depend on it).
    const double cv = 1.0 / 1024.0;
    found = {};
    ok = 1;
    for (int level = top; level >= 0; --level) {
        const LkPyramid::Level& I = from.level(level);
        const LkPyramid::Level& J = to.level(level);
        const float s = 1.f / float(1 << level);
        Point2f prev{point.x * s, point.y * s};
        Point2f next;
        if (level == top) next = guess ? Point2f{guess->x * s, guess->y * s} : prev;
        else next = {found.x * 2.f, found.y * 2.f};
        found = next;
        prev.x -= half, prev.y -= half;
        const int ix = int(std::floor(prev.x)), iy = int(std::floor(prev.y));
        if (ix < -win || ix >= I.w || iy < -win || iy >= I.h) {
            if (level == 0) ok = 0;
            continue;
        }
        const float a = prev.x - float(ix), b = prev.y - float(iy);
        const float w00 = (1 - a) * (1 - b), w01 = a * (1 - b), w10 = (1 - a) * b, w11 = a * b;
        double A11 = 0, A12 = 0, A22 = 0;
        for (int y = 0; y < win; ++y) {
            const float* r0 = I.img_at(ix, iy + y);
            const float* r1 = r0 + I.pw;
            const float* x0 = I.dx_at(ix, iy + y);
            const float* x1 = x0 + I.pw;
            const float* y0 = I.dy_at(ix, iy + y);
            const float* y1 = y0 + I.pw;
            for (int x = 0; x < win; ++x) {
                const std::size_t k = std::size_t(y) * win + x;
                Iw[k] = r0[x] * w00 + r0[x + 1] * w01 + r1[x] * w10 + r1[x + 1] * w11;
                const float gx = x0[x] * w00 + x0[x + 1] * w01 + x1[x] * w10 + x1[x + 1] * w11;
                const float gy = y0[x] * w00 + y0[x + 1] * w01 + y1[x] * w10 + y1[x + 1] * w11;
                Ixw[k] = gx, Iyw[k] = gy;
                A11 += double(gx) * gx, A12 += double(gx) * gy, A22 += double(gy) * gy;
            }
        }
        A11 *= cv, A12 *= cv, A22 *= cv;
        const double min_eig = (A22 + A11 - std::sqrt((A11 - A22) * (A11 - A22) + 4 * A12 * A12)) / (2.0 * area);
        const double D = A11 * A22 - A12 * A12;
        if (min_eig < o.min_eigen || D < FLT_EPSILON) {
            if (level == 0) ok = 0;
            continue;
        }
        const double invD = 1.0 / D;
        Point2f np{next.x - half, next.y - half};
        Point2f prev_delta{};
        for (int j = 0; j < o.max_iterations; ++j) {
            const int jx = int(std::floor(np.x)), jy = int(std::floor(np.y));
            if (jx < -win || jx >= J.w || jy < -win || jy >= J.h) {
                if (level == 0) ok = 0;
                break;
            }
            const float c = np.x - float(jx), e = np.y - float(jy);
            const float v00 = (1 - c) * (1 - e), v01 = c * (1 - e), v10 = (1 - c) * e, v11 = c * e;
            double b1 = 0, b2 = 0;
            for (int y = 0; y < win; ++y) {
                const float* r0 = J.img_at(jx, jy + y);
                const float* r1 = r0 + J.pw;
                for (int x = 0; x < win; ++x) {
                    const std::size_t k = std::size_t(y) * win + x;
                    const float diff = (r0[x] * v00 + r0[x + 1] * v01 + r1[x] * v10 + r1[x + 1] * v11) - Iw[k];
                    b1 += double(diff) * Ixw[k], b2 += double(diff) * Iyw[k];
                }
            }
            b1 *= cv, b2 *= cv;
            const Point2f delta{float((A12 * b2 - A22 * b1) * invD), float((A12 * b1 - A11 * b2) * invD)};
            np.x += delta.x, np.y += delta.y;
            found = {np.x + half, np.y + half};
            if (double(delta.x) * delta.x + double(delta.y) * delta.y <= eps2) break;
            if (j > 0 && std::abs(delta.x + prev_delta.x) < 0.01f && std::abs(delta.y + prev_delta.y) < 0.01f) {
                found.x -= delta.x * 0.5f, found.y -= delta.y * 0.5f;
                break;
            }
            prev_delta = delta;
        }
    }
}

}  // namespace

void track_points(const LkPyramid& from, const LkPyramid& to, const std::vector<Point2f>& points,
                  std::vector<Point2f>& found, std::vector<std::uint8_t>& ok, const CornerTrackOptions& o,
                  const std::vector<Point2f>* guess) {
    const std::size_t n = points.size();
    found.assign(n, {});
    ok.assign(n, 1);
    const int top = std::min(from.levels(), to.levels()) - 1;
    if (top < 0 || n == 0) {
        std::fill(ok.begin(), ok.end(), std::uint8_t(0));
        return;
    }
    const std::size_t window_px = std::size_t(o.window) * std::size_t(o.window);
    const int workers = o.workers > 0 ? int(std::min<std::size_t>(std::size_t(o.workers), n)) : detail::worker_count(n, 64);
    detail::parallel_chunks(n, workers, [&](int, std::size_t begin, std::size_t end) {
        std::vector<float> scratch(3 * window_px);
        for (std::size_t i = begin; i < end; ++i)
            track_one(from, to, top, points[i], guess ? &(*guess)[i] : nullptr, found[i], ok[i], o, scratch.data(),
                      scratch.data() + window_px, scratch.data() + 2 * window_px);
    });
}

// ------------------------------------------------------------------------------------------------ homography

std::optional<Homography> ransac_homography(const std::vector<Point2f>& src, const std::vector<Point2f>& dst,
                                            const CornerTrackOptions& o, std::vector<std::uint8_t>* inlier_mask) {
    const int count = int(std::min(src.size(), dst.size()));
    if (inlier_mask) inlier_mask->assign(std::size_t(count), 0);
    if (count < 4) return std::nullopt;
    H9 best{};
    std::vector<std::uint8_t> mask, best_mask;
    const float thr2 = float(o.ransac_px * o.ransac_px);
    int max_good = 0;
    if (count == 4) {
        if (!dlt(src.data(), dst.data(), 4, best)) return std::nullopt;
        best_mask.assign(4, 1);
        max_good = 4;
    } else {
        // OpenCV RANSACPointSetRegistrator::run, its random generator seeded as there.
        CvRng rng(~std::uint64_t(0));
        int niters = std::max(o.ransac_iterations, 1);
        Point2f ms[4], md[4];
        for (int iter = 0; iter < niters; ++iter) {
            int got = 0, attempts = 0;
            const int max_attempts = 10000;
            for (; attempts < max_attempts; ++attempts) {
                int idx[4];
                for (got = 0; got < 4;) {
                    int k;
                    for (;;) {
                        k = idx[got] = rng.uniform(0, count);
                        int j = 0;
                        for (; j < got; ++j)
                            if (k == idx[j]) break;
                        if (j == got) break;
                    }
                    ms[got] = src[std::size_t(k)], md[got] = dst[std::size_t(k)];
                    ++got;
                }
                if (!check_subset(ms, md)) continue;
                break;
            }
            if (got != 4 || attempts >= max_attempts) {
                if (iter == 0) return std::nullopt;
                break;
            }
            H9 model;
            if (!dlt(ms, md, 4, model)) continue;
            const int good = find_inliers(src, dst, model, thr2, mask);
            if (good > std::max(max_good, 3)) {
                std::swap(mask, best_mask);
                best = model;
                max_good = good;
                niters = update_iterations(o.ransac_confidence, double(count - good) / count, 4, niters);
            }
        }
        if (max_good <= 0) return std::nullopt;
        // OpenCV findHomography: the DLT again on all the inliers, then Levenberg-Marquardt on them.
        std::vector<Point2f> is, id;
        for (int i = 0; i < count; ++i)
            if (best_mask[std::size_t(i)]) is.push_back(src[std::size_t(i)]), id.push_back(dst[std::size_t(i)]);
        H9 all;
        if (dlt(is.data(), id.data(), int(is.size()), all)) best = all;
        refine_lm(is, id, best, o.refine_iterations);
    }
    for (double v : best)
        if (!std::isfinite(v)) return std::nullopt;
    Homography H;
    H.h = best;
    H.matches = count;
    H.inliers = max_good;
    H.inlier_share = double(max_good) / count;
    if (inlier_mask) *inlier_mask = best_mask;
    return H;
}

MotionSupport motion_support(const std::vector<Point2f>& src, const std::vector<std::uint8_t>& mask,
                             int width, int height) {
    if (width <= 0 || height <= 0 || src.size() != mask.size())
        throw std::invalid_argument("Invalid motion support dimensions or mask length");
    std::array<bool, 40> covered{};
    for (std::size_t i = 0; i < src.size(); ++i) {
        if (!mask[i]) continue;
        const auto [x, y] = src[i];
        if (!std::isfinite(x) || !std::isfinite(y)) throw std::invalid_argument("Nonfinite motion inlier");
        const int col = int(std::clamp(x * 8.f / float(width), 0.f, 7.f));
        const int row = int(std::clamp(y * 5.f / float(height), 0.f, 4.f));
        covered[std::size_t(8 * row + col)] = true;
    }
    return {int(std::count(covered.begin(), covered.end(), true))};
}

static std::optional<Homography> fit_corners(const Grey8& a, const Grey8& b, const CornerTrackOptions& o,
                                             const std::vector<Point2f>& p, bool local) {
    if (int(p.size()) < o.min_points) return std::nullopt;
    const LkPyramid pa(a, o), pb(b, o);
    std::vector<Point2f> q, back;
    std::vector<std::uint8_t> st, st2;
    track_points(pa, pb, p, q, st, o);
    track_points(pb, pa, q, back, st2, o);
    std::vector<Point2f> src, dst;
    const float lim = float(o.back_max_px);
    for (std::size_t i = 0; i < p.size(); ++i) {
        const float dx = back[i].x - p[i].x, dy = back[i].y - p[i].y;
        if (st[i] && st2[i] && std::sqrt(dx * dx + dy * dy) < lim) src.push_back(p[i]), dst.push_back(q[i]);
    }
    if (int(src.size()) < o.min_points) return std::nullopt;
    std::vector<std::uint8_t> mask;
    auto result = ransac_homography(src, dst, o, &mask);
    if (local && result) {
        // Reject a line of matches or a compact cluster on one moving detail.
        if (result->inliers < o.min_points || result->inlier_share < 0.65) return std::nullopt;
        double xx = 0, yy = 0, xy = 0, x = 0, y = 0;
        for (std::size_t i = 0; i < src.size(); ++i) if (mask[i]) {
            const double u = src[i].x, v = src[i].y;
            x += u; y += v; xx += u*u; yy += v*v; xy += u*v;
        }
        const double n = result->inliers;
        xx = (xx - x*x/n)/n; yy = (yy - y*y/n)/n; xy = (xy - x*y/n)/n;
        if (xx*yy - xy*xy < 36.0 * (xx + yy)) return std::nullopt;
    }
    if (result) result->support = motion_support(src, mask, a.width, a.height);
    return result;
}

std::optional<Homography> corner_homography(const Grey8& a, const Grey8& b, const CornerTrackOptions& o) {
    return fit_corners(a, b, o, good_corners(a, o), false);
}

std::optional<Homography> region_homography(const Grey8& a, const Grey8& b, const std::vector<float>& region) {
    const int w = a.width;
    if (w < 32 || a.height < 32 || b.width != w || b.height != a.height || !a.data || !b.data ||
        a.stride < w || b.stride < w || region.size() != std::size_t(w) * a.height) return std::nullopt;
    CornerTrackOptions options;
    options.max_corners = 4000;
    options.min_distance = 4;
    options.workers = 4;
    std::vector<Point2f> points;
    for (auto p : good_corners(a, options)) {
        if (region[std::size_t(p.y) * w + int(p.x)] > 0.5f) points.push_back(p);
        if (points.size() == 600) break;
    }
    const auto fit = fit_corners(a, b, options, points, true);
    if (fit && fit->inliers < int(points.size() * 0.35)) return std::nullopt;
    return fit;
}

}  // namespace rudra
