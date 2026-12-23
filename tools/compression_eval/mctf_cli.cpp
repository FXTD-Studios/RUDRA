// Harness: yuv420p16le frames on stdin -> MotionClean -> yuv420p16le on stdout.
// usage: mctf_cli W H [radius sigma csigma step block search strength]
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "rudra/core/motion_clean.hpp"
using namespace rudra;
int main(int argc, char** argv) {
    const int w = std::atoi(argv[1]), h = std::atoi(argv[2]);
    MotionCleanOptions o;
    if (argc > 3) o.radius = std::atoi(argv[3]);
    if (argc > 4) o.sigma = float(std::atof(argv[4]));
    if (argc > 5) o.chroma_sigma = float(std::atof(argv[5]));
    if (argc > 6) o.step = std::atoi(argv[6]);
    if (argc > 7) o.block = std::atoi(argv[7]);
    if (argc > 8) o.search = std::atoi(argv[8]);
    if (argc > 9) o.strength = float(std::atof(argv[9]));
    const int cw = w / 2, ch = h / 2;
    const size_t ny = size_t(w) * h, nc = size_t(cw) * ch, one = (ny + 2 * nc);
    std::vector<unsigned short> buf(one);
    MotionClean mc(o);
    auto emit = [&](const YuvFrame& f) {
        std::vector<unsigned short> o16(one);
        auto put = [](float v) { int q = int(v * 256.f + 0.5f); return (unsigned short)(q < 0 ? 0 : q > 65535 ? 65535 : q); };
        for (size_t i = 0; i < ny; ++i) o16[i] = put(f.y[i]);
        for (size_t i = 0; i < nc; ++i) o16[ny + i] = put(f.u[i]), o16[ny + nc + i] = put(f.v[i]);
        fwrite(o16.data(), 2, one, stdout);
    };
    while (fread(buf.data(), 2, one, stdin) == one) {
        YuvFrame f;
        f.width = w, f.height = h, f.cw = cw, f.ch = ch;
        f.y.resize(ny), f.u.resize(nc), f.v.resize(nc);
        for (size_t i = 0; i < ny; ++i) f.y[i] = buf[i] / 256.f;
        for (size_t i = 0; i < nc; ++i) f.u[i] = buf[ny + i] / 256.f, f.v[i] = buf[ny + nc + i] / 256.f;
        mc.push(std::move(f));
        while (mc.ready()) emit(mc.pop());
    }
    mc.finish();
    while (mc.ready()) emit(mc.pop());
}
